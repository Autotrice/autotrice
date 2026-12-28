// S4-3: EnterPlan & EnterBatch CR 616.1a-g evaluation and replacement execution (see server_enter_event.h).

#include "server_enter_event.h"

#include "../server.h"
#include "../server_room.h"
#include "effect_handler.h"
#include "effect_support.h"
#include "effects/replacement_body.h"
#include "effects/replacement_order.h"
#include "server_cant_actions.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_enter_copy.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_life_statics.h"
#include "server_lost_abilities.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_prepared.h"
#include "server_rules_support.h"
#include "server_text_box_swap.h"

#include <QHash>
#include <QRegularExpression>
#include <algorithm>
#include <functional>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/cant_attach.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effects/alter_attribute.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/gap_report.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/lose_abilities.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/set_state_spec.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>

namespace
{

void recordUntappedGap(Server_Game *game, const Server_Card *card, EnterPlan &plan)
{
    if (plan.untappedGapRecorded) {
        return;
    }
    plan.untappedGapRecorded = true;
    gaplog::noteResolveGap(game, QStringLiteral("refused:enters-untapped"), card->getName(), {},
                           QStringLiteral("Moved"), QStringLiteral("EntersUntapped"), QStringLiteral("enter"));
}

void emitPreMoveRefusal(Server_Game *game,
                        Server_AbstractPlayer *controller,
                        const Server_Card *card,
                        const EnterPlan::DeferredNotice &notice,
                        GameEventStorage &ges)
{
    gaplog::noteResolveGap(game, QStringLiteral("pick:enter-choice-manual"), card->getName(), {}, {},
                           QStringLiteral("%1: %2").arg(notice.what, notice.reason), notice.gapBucket);
    Event_GameLogNotice eventNotice;
    eventNotice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
    eventNotice.set_card_id(card->getId());
    eventNotice.set_card_name(effecthandlers::nameOf(card).toStdString());
    eventNotice.set_zone_name(ZoneNames::TABLE);
    eventNotice.set_reason(QStringLiteral("%1 by hand: %2").arg(notice.what, notice.reason).toStdString());
    game->enqueueRefusal(eventNotice, controller->getPlayerId(), card, ges);
}

struct ExistingLossResult
{
    AbilityLossKind kind = AbilityLossKind::None;
    bool losesIntrinsic = false;
    bool intrinsicUncertain = false;
};

bool hasBattlefieldEffectZone(const rules::ScriptAbility &ability)
{
    return rules::AffectedZones::parse(ability).names(QStringLiteral("Battlefield")) &&
           rules::effectZoneNames(ability, QStringLiteral("Battlefield"));
}

rules::Match matchQuietly(const rules::ValidSelector &selector, const rules::CardFacts &facts)
{
    rules::GapHandlerScope muteGaps(nullptr, nullptr);
    return selector.matches(facts);
}

bool conditionReadsKeywordsLookahead(const rules::StaticCondition &condition)
{
    if (condition.conditional && condition.hasPresence && !condition.presentSelector.keywordsRead().isEmpty()) {
        return true;
    }
    return condition.secondPresence && conditionReadsKeywordsLookahead(*condition.secondPresence);
}

bool isKeywordCounterLookahead(const QString &name)
{
    static const QSet<QString> names = {
        QStringLiteral("flying"),     QStringLiteral("first strike"), QStringLiteral("double strike"),
        QStringLiteral("deathtouch"), QStringLiteral("decayed"),      QStringLiteral("exalted"),
        QStringLiteral("haste"),      QStringLiteral("hexproof"),     QStringLiteral("indestructible"),
        QStringLiteral("lifelink"),   QStringLiteral("menace"),       QStringLiteral("reach"),
        QStringLiteral("shadow"),     QStringLiteral("trample"),      QStringLiteral("vigilance"),
    };
    return names.contains(name.trimmed().toLower());
}

bool anyKeywordModifiersLookahead(Server_Game *game,
                                  const QList<Server_Player *> &players,
                                  const rules::CardScriptLibrary &library,
                                  const QSet<const Server_Card *> &excluded,
                                  const rules::CardFace *enteringFace = nullptr,
                                  const QStringList &enteringAddedKeywords = {},
                                  const QMap<QString, int> &enteringCounters = {})
{
    if (!enteringAddedKeywords.isEmpty()) {
        return true;
    }
    for (auto it = enteringCounters.cbegin(); it != enteringCounters.cend(); ++it) {
        if (it.value() > 0 && isKeywordCounterLookahead(it.key().trimmed().toLower())) {
            return true;
        }
    }
    if (enteringFace) {
        for (const rules::ScriptAbility &line : enteringFace->statics) {
            if (line.has(QStringLiteral("AddKeyword")) || line.has(QStringLiteral("AddStaticAbility"))) {
                return true;
            }
        }
    }
    if (game) {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (!buff.addKeywords.isEmpty() || !buff.removeKeywords.isEmpty()) {
                return true;
            }
        }
        if (!serverrules::effectStaticSources(game, library).isEmpty()) {
            return true;
        }
    }
    for (const Server_Player *player : players) {
        for (const Server_Card *perm : serverrules::permanentsOf(player)) {
            if (excluded.contains(perm)) {
                continue;
            }
            if (!perm->getCopyMods().addKeywords.isEmpty() || perm->isSuspected() || perm->getSuspendCastBy() >= 0 ||
                perm->hasEnterHaste()) {
                return true;
            }
            for (const QString &type : perm->getCounterTypes()) {
                if (isKeywordCounterLookahead(type)) {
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

/// Whether a type-changing line of a permanent is settled for the board being asked about.
using SettledTypeLine = std::function<
    bool(const Server_Player *, const Server_Card *, const rules::CardFace &, const rules::ScriptAbility &)>;

bool anyExistingUncertainTypeChanger(const QList<Server_Player *> &players,
                                     const rules::CardScriptLibrary &library,
                                     const QSet<const Server_Card *> &excluded,
                                     const SettledTypeLine &settled = {})
{
    auto cardHasUncertain = [&](const Server_Player *player, const Server_Card *card, const rules::CardFace *face) {
        if (excluded.contains(card) || card->getFaceDown() || !face) {
            return false;
        }
        for (const rules::ScriptAbility &ability : face->statics) {
            if (!rules::changesTypes(ability) || !hasBattlefieldEffectZone(ability)) {
                continue;
            }
            const rules::TypeGrant grant = serverrules::typeGrantOf(*face, ability);
            static const QStringList cardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                                  "Kindred",  "Land",   "Planeswalker", "Sorcery",     "Tribal"};
            bool subtypesOnly = grant.supported() && !grant.removal.any();
            for (const QString &type : grant.types) {
                subtypesOnly = subtypesOnly && !cardTypes.contains(type);
            }
            if (!subtypesOnly && !(settled && settled(player, card, *face, ability))) {
                return true;
            }
        }
        return false;
    };
    if (!players.isEmpty()) {
        if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(players.first()->getGame(), library)) {
            serverrules::ensureStaticIndex(*cache);
            for (const serverrules::BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
                if (cardHasUncertain(ref.player, ref.card, ref.printedFace)) {
                    return true;
                }
            }
            return false;
        }
    }
    for (const Server_Player *player : players) {
        for (const Server_Card *card : serverrules::permanentsOf(player)) {
            if (excluded.contains(card) || card->getFaceDown()) {
                continue;
            }
            if (cardHasUncertain(player, card, serverrules::printedFaceOf(library, card))) {
                return true;
            }
        }
    }
    return false;
}

/// A type line whose selector didn't match when its turn came in timestamp order.
struct SkippedTypeLine
{
    rules::ValidSelector affected;
    rules::CardFacts facts; ///< asked from the line's own source
    bool removesLand = false;
};

/// A later line can change whether a skipped one applies (CR 613.8), which the timestamp-ordered pass doesn't apply.
/// Matches the skipped lines again on the types as they are now, and marks the types uncertain only if one could apply.
/// Returns whether it did.
bool recheckSkippedTypeLines(const QList<SkippedTypeLine> &skipped,
                             const QStringList &types,
                             bool changeling,
                             bool &typesUncertain,
                             bool &intrinsicUncertain)
{
    const bool typesMutable = typesUncertain;
    bool mayApply = false;
    for (const SkippedTypeLine &line : skipped) {
        rules::CardFacts facts = line.facts;
        facts.types = types;
        facts.changeling = changeling;
        facts.typesMutable = typesMutable;
        if (matchQuietly(line.affected, facts) == rules::Match::No) {
            continue;
        }
        mayApply = true;
        typesUncertain = true;
        intrinsicUncertain = intrinsicUncertain || line.removesLand;
    }
    return mayApply;
}

struct ExistingTypesResult
{
    QStringList types;
    bool typesKnown = false;
    bool changeling = false;
    bool typesUncertain = false;
    bool losesIntrinsic = false;
    bool intrinsicUncertain = false;
};

ExistingTypesResult existingTypesOf(const QList<Server_Player *> &players,
                                    const rules::CardScriptLibrary &library,
                                    const Server_Card *target,
                                    const QSet<const Server_Card *> &excluded)
{
    ExistingTypesResult res;
    if (!target || target->getFaceDown()) {
        if (target && target->getFaceDown()) {
            res.typesKnown = true;
            res.types = {QStringLiteral("Creature")};
        }
        return res;
    }
    const rules::CardFace *ownFace = serverrules::printedFaceOf(library, target);
    if (!ownFace) {
        return res;
    }
    res.typesKnown = true;
    res.types = ownFace->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    target->getCopyMods().applyToTypes(res.types);
    for (const QString &kw : ownFace->keywords) {
        if (kw.trimmed() == QLatin1String("Changeling")) {
            res.changeling = true;
        }
    }
    for (const QString &kw : target->getCopyMods().addKeywords) {
        if (kw.trimmed() == QLatin1String("Changeling")) {
            res.changeling = true;
        }
    }
    const Server_CardZone *tZone = target->getZone();
    const Server_AbstractPlayer *tOwner = tZone ? tZone->getPlayer() : nullptr;

    struct TypeSrc
    {
        const Server_Player *player = nullptr;
        const Server_Card *card = nullptr;
        const rules::CardFace *face = nullptr;
        const rules::ScriptAbility *ability = nullptr;
        quint64 timestamp = 0;
    };
    QList<TypeSrc> sources;
    if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(library, target)) {
        serverrules::ensureStaticIndex(*cache);
        for (const serverrules::BoardEvalCache::StaticCardRef &ref : cache->typeGrantCards) {
            if (excluded.contains(ref.card) || !ref.printedFace) {
                continue;
            }
            for (const rules::ScriptAbility &ability : ref.printedFace->statics) {
                if (rules::changesTypes(ability) && hasBattlefieldEffectZone(ability)) {
                    sources.append({ref.player, ref.card, ref.printedFace, &ability, ref.card->getTimestamp()});
                }
            }
        }
    } else {
        for (const Server_Player *player : players) {
            for (const Server_Card *source : serverrules::permanentsOf(player)) {
                if (excluded.contains(source) || source->getFaceDown()) {
                    continue;
                }
                const rules::CardFace *sFace = serverrules::printedFaceOf(library, source);
                if (!sFace) {
                    continue;
                }
                for (const rules::ScriptAbility &ability : sFace->statics) {
                    if (rules::changesTypes(ability) && hasBattlefieldEffectZone(ability)) {
                        sources.append({player, source, sFace, &ability, source->getTimestamp()});
                    }
                }
            }
        }
    }
    std::stable_sort(sources.begin(), sources.end(),
                     [](const TypeSrc &a, const TypeSrc &b) { return a.timestamp < b.timestamp; });

    static const QStringList cardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                          "Kindred",  "Land",   "Planeswalker", "Sorcery",     "Tribal"};
    const QStringList baseTypes = res.types;
    const bool baseChangeling = res.changeling;
    QList<serverrules::TypeGrantStep> steps;
    QList<SkippedTypeLine> skippedLines;

    for (const TypeSrc &ts : sources) {
        bool removesLand = false;
        const rules::TypeGrant grant = serverrules::typeGrantOf(*ts.face, *ts.ability, &removesLand);
        rules::CardFacts tfMutable = serverrules::factsOf(library, target, tOwner == ts.player, ts.card == target,
                                                          ts.card->getParentCard() == target, ts.card);
        tfMutable.typesMutable = true;
        tfMutable.types = res.types;
        tfMutable.changeling = res.changeling;

        if (!grant.supported()) {
            QStringList why;
            const QString sel = rules::continuousAffectedSelector(*ts.ability, why);
            if (why.isEmpty() && !sel.isEmpty()) {
                const rules::ValidSelector parsed = rules::ValidSelector::parse(sel);
                if (parsed.isSupported() && matchQuietly(parsed, tfMutable) == rules::Match::No) {
                    continue;
                }
            }
            res.typesUncertain = true;
            if (ts.ability->has(QStringLiteral("RemoveLandTypes"))) {
                res.intrinsicUncertain = true;
            }
            continue;
        }
        if (grant.station > 0 &&
            ts.card->getCounter(ts.card->counterIdForType(QStringLiteral("CHARGE"))) < grant.station) {
            continue;
        }
        if (matchQuietly(grant.affected, tfMutable) == rules::Match::No) {
            continue;
        }
        rules::CardFacts tfCurrent = tfMutable;
        tfCurrent.typesMutable = res.typesUncertain;
        const rules::Match m = grant.affected.matches(tfCurrent);
        if (m == rules::Match::Unknown) {
            res.typesUncertain = true;
            if (removesLand) {
                res.intrinsicUncertain = true;
            }
            continue;
        }
        if (m == rules::Match::No) {
            skippedLines.append({grant.affected, tfMutable, removesLand});
            continue;
        }
        if (grant.condition.conditional) {
            const rules::BoardView board = serverrules::buildBoard(
                players, library, ts.player, ts.card, anyExistingUncertainTypeChanger(players, library, excluded));
            const rules::Match g = grant.condition.evaluate(grant.condition.measure(board, ts.face->svars));
            if (g == rules::Match::Unknown) {
                res.typesUncertain = true;
                if (removesLand) {
                    res.intrinsicUncertain = true;
                }
                continue;
            }
            if (g != rules::Match::Yes) {
                continue;
            }
        }
        QStringList gTypes = grant.types;
        if (grant.chosenType && !ts.card->getChosenType().isEmpty() && !cardTypes.contains(ts.card->getChosenType())) {
            gTypes.append(ts.card->getChosenType());
        } else if (grant.chosenType && grant.removal.any()) {
            continue;
        }
        steps.append({gTypes, removesLand, grant.removal, grant.allCreatureTypes});
        res.types = baseTypes;
        bool loses = false;
        serverrules::applyTypeGrants(res.types, steps, &loses);
        res.losesIntrinsic = loses;
        res.changeling = serverrules::changelingAfter(res.types, baseChangeling, steps);
        // After every step: a type one line gives and a later one takes away still counts.
        recheckSkippedTypeLines(skippedLines, res.types, res.changeling, res.typesUncertain, res.intrinsicUncertain);
    }
    return res;
}

ExistingLossResult existingCardLoss(Server_Game *game,
                                    const rules::CardScriptLibrary &library,
                                    const Server_Card *card,
                                    const QSet<const Server_Card *> &excluded)
{
    ExistingLossResult res;
    if (!game || !card || !game->getAutomateCardEffects() || card->isOfferedTrigger() || !serverrules::exists(card)) {
        return res;
    }
    const Server_CardZone *zone = card->getZone();
    if (!zone || zone->getName() != ZoneNames::TABLE) {
        return res;
    }

    const QList<Server_Player *> players = serverrules::livePlayers(game);
    // Layer 4: check RemoveLandTypes$ True (Blood Moon) excluding `excluded`.
    const ExistingTypesResult cardLayer4 = existingTypesOf(players, library, card, excluded);
    res.losesIntrinsic = cardLayer4.losesIntrinsic;
    res.intrinsicUncertain = cardLayer4.intrinsicUncertain;

    // Layer 6: RemoveAllAbilities$ True excluding `excluded`.
    struct Rem
    {
        const Server_Player *player = nullptr;
        const Server_Card *source = nullptr;
        const rules::CardFace *face = nullptr;
        const rules::ScriptAbility *ability = nullptr;
        const serverrules::EffectStaticSource *effect = nullptr;
        rules::LoseAbilitiesStatic spec;
        bool uncertain = false;
    };
    QList<Rem> removers;
    serverrules::BoardEvalCache *evalCache = serverrules::activeEvalCache(game, library);
    if (evalCache) {
        serverrules::ensureStaticIndex(*evalCache);
        if (!evalCache->anyRemoveAllAbilities) {
            return res;
        }
        for (const serverrules::BoardEvalCache::StaticCardRef &ref : evalCache->cardsWithStatics) {
            if (!ref.hasRemoveAllAbilities || excluded.contains(ref.card) || !ref.printedFace) {
                continue;
            }
            for (const rules::ScriptAbility &ability : ref.printedFace->statics) {
                if (!ability.has(QStringLiteral("RemoveAllAbilities")) || !hasBattlefieldEffectZone(ability)) {
                    continue;
                }
                rules::LoseAbilitiesStatic spec = rules::cachedLoseAbilitiesStatic(*ref.printedFace, ability);
                if (spec.present) {
                    removers.append({ref.player, ref.card, ref.printedFace, &ability, nullptr, std::move(spec), false});
                }
            }
        }
    } else {
        for (const Server_Player *player : players) {
            for (const Server_Card *source : serverrules::permanentsOf(player)) {
                if (excluded.contains(source) || source->getFaceDown()) {
                    continue;
                }
                const rules::CardFace *sFace = serverrules::printedFaceOf(library, source);
                if (!sFace) {
                    continue;
                }
                for (const rules::ScriptAbility &ability : sFace->statics) {
                    if (!ability.has(QStringLiteral("RemoveAllAbilities")) || !hasBattlefieldEffectZone(ability)) {
                        continue;
                    }
                    rules::LoseAbilitiesStatic spec = rules::cachedLoseAbilitiesStatic(*sFace, ability);
                    if (spec.present) {
                        removers.append({player, source, sFace, &ability, nullptr, std::move(spec), false});
                    }
                }
            }
        }
    }
    // Kept until the end of this function: the removers point into it.
    const QList<serverrules::EffectStaticSource> effectSources = serverrules::effectStaticSources(game, library);
    for (const serverrules::EffectStaticSource &effect : effectSources) {
        if (!effect.ability.has(QStringLiteral("RemoveAllAbilities"))) {
            continue;
        }
        rules::LoseAbilitiesStatic spec = rules::LoseAbilitiesStatic::parse(effect.ability, effect.face->svars);
        if (spec.present) {
            removers.append(
                {effect.controller, effect.card, effect.face, &effect.ability, &effect, std::move(spec), false});
        }
    }
    if (removers.isEmpty()) {
        return res;
    }
    bool anyKwReader = false;
    for (const Rem &r : removers) {
        if (!r.spec.affected.keywordsRead().isEmpty() || conditionReadsKeywordsLookahead(r.spec.condition)) {
            anyKwReader = true;
            break;
        }
    }
    const bool kwMods = anyKwReader && anyKeywordModifiersLookahead(game, players, library, excluded);
    std::optional<bool> boardTypesMutable;
    auto evalOn = [&](const Rem &r, const Server_Card *target) -> rules::Match {
        const Server_CardZone *tz = target ? target->getZone() : nullptr;
        const Server_AbstractPlayer *tc = tz ? tz->getPlayer() : nullptr;
        if (!tc) {
            return rules::Match::No;
        }
        auto tFacts = [&] {
            rules::CardFacts facts = serverrules::factsOf(library, target, tc == r.player, target == r.source,
                                                          r.source && r.source->getParentCard() == target, r.source);
            if (r.effect) {
                serverrules::markRemembered(facts, *r.effect, target);
            }
            const ExistingTypesResult layer4 =
                (target == card) ? cardLayer4 : existingTypesOf(players, library, target, excluded);
            if (layer4.typesKnown) {
                facts.typesKnown = true;
                facts.types = layer4.types;
                facts.changeling = layer4.changeling;
            }
            facts.typesMutable = layer4.typesUncertain;
            return facts;
        };
        if (!r.spec.supported()) {
            QStringList why;
            const QString sel = rules::continuousAffectedSelector(*r.ability, why);
            if (!why.isEmpty() || sel.isEmpty()) {
                return rules::Match::Unknown;
            }
            const rules::ValidSelector parsed = rules::ValidSelector::parse(sel);
            if (!parsed.isSupported()) {
                return rules::Match::Unknown;
            }
            return parsed.matches(tFacts()) == rules::Match::No ? rules::Match::No : rules::Match::Unknown;
        }
        if (kwMods &&
            (!r.spec.affected.keywordsRead().isEmpty() || conditionReadsKeywordsLookahead(r.spec.condition))) {
            return rules::Match::Unknown;
        }
        rules::Match gate = rules::Match::Yes;
        if (r.spec.condition.conditional) {
            if (!boardTypesMutable) {
                boardTypesMutable = anyExistingUncertainTypeChanger(players, library, excluded);
            }
            const rules::BoardView board =
                serverrules::buildBoard(players, library, r.player, r.source, *boardTypesMutable);
            gate = r.spec.condition.evaluate(r.spec.condition.measure(board, r.face->svars));
            if (gate == rules::Match::No) {
                return rules::Match::No;
            }
        }
        const rules::Match m = r.spec.affected.matches(tFacts());
        if (m == rules::Match::No) {
            return rules::Match::No;
        }
        return (gate == rules::Match::Unknown || m == rules::Match::Unknown) ? rules::Match::Unknown
                                                                             : rules::Match::Yes;
    };
    for (Rem &r : removers) {
        if (r.effect || !r.source) {
            continue;
        }
        for (const Rem &other : removers) {
            if (evalOn(other, r.source) != rules::Match::No) {
                r.uncertain = true;
                break;
            }
        }
    }
    bool anyDef = false;
    bool anyUnk = false;
    for (const Rem &r : removers) {
        const rules::Match m = evalOn(r, card);
        if (m == rules::Match::No) {
            continue;
        }
        if (m == rules::Match::Yes && r.spec.supported() && !r.uncertain) {
            anyDef = true;
        } else {
            anyUnk = true;
        }
    }
    res.kind = anyDef ? AbilityLossKind::Lost : (anyUnk ? AbilityLossKind::Unknown : AbilityLossKind::None);
    return res;
}

/// C2b (Archelos shape): `IsPresent$ Card.Self+tapped|untapped` gates a global enters-(un)tapped line on its holder.
bool holderStateHolds(const rules::ReplacementSpec &spec, const Server_Card *holder)
{
    switch (spec.entersTappedHolder) {
        case rules::ReplacementSpec::HolderState::Tapped:
            return holder->getTapped();
        case rules::ReplacementSpec::HolderState::Untapped:
            return !holder->getTapped();
        case rules::ReplacementSpec::HolderState::Any:
            break;
    }
    return true;
}

/// `ActiveZones$`: a permanent's line is active only while the permanent is in one of the zones it names (empty
/// means the line works wherever the permanent is).
bool holderZoneActive(const rules::ReplacementSpec &spec, const Server_Card *holder)
{
    if (spec.activeZones.isEmpty()) {
        return true;
    }
    const Server_CardZone *zone = holder ? holder->getZone() : nullptr;
    const QString name = zone ? zone->getName() : QString();
    for (const QString &forge : spec.activeZones) {
        if ((forge == QLatin1String("Battlefield") && name == QLatin1String(ZoneNames::TABLE)) ||
            (forge == QLatin1String("Command") && name == QLatin1String(ZoneNames::COMMAND))) {
            return true;
        }
    }
    return false;
}

/// The zone the entering card is coming from (its zone before the move), as Forge names it; empty when unknown.
QString
forgeOriginOf(const Server_Card *card, const rules::CardFacts &facts, const rules::TurnHistory *history = nullptr)
{
    const Server_CardZone *from = card ? card->getZone() : nullptr;
    // Before the move the card is still in its origin zone; once placed, only the turn history can say where from.
    QString zone = from ? from->getName() : QString();
    if (zone.isEmpty() || zone == QLatin1String(ZoneNames::TABLE)) {
        zone = facts.enteredFromZone;
    }
    if (zone.isEmpty() && history && card) {
        zone = history->entered.value(reinterpret_cast<quintptr>(card));
    }
    if (zone == QLatin1String(ZoneNames::STACK)) {
        return QStringLiteral("Stack");
    }
    if (zone == QLatin1String(ZoneNames::HAND)) {
        return QStringLiteral("Hand");
    }
    if (zone == QLatin1String(ZoneNames::GRAVE)) {
        return QStringLiteral("Graveyard");
    }
    if (zone == QLatin1String(ZoneNames::EXILE)) {
        return QStringLiteral("Exile");
    }
    if (zone == QLatin1String(ZoneNames::DECK)) {
        return QStringLiteral("Library");
    }
    if (zone == QLatin1String(ZoneNames::COMMAND)) {
        return QStringLiteral("Command");
    }
    return QString();
}

/// `Origin$`: the zone the entering card is coming from, as Forge names it. Unknown (a token, or a card already on
/// the battlefield) is Match::Unknown: the caller reports tapped-unknown so the line stays manual rather than being
/// skipped.
rules::Match originMatches(const rules::ReplacementSpec &spec,
                           const Server_Card *card,
                           const rules::CardFacts &facts,
                           const rules::TurnHistory *history = nullptr)
{
    if (spec.origins.isEmpty() || spec.origins.contains(QStringLiteral("Any"))) {
        return rules::Match::Yes;
    }
    const QString forge = forgeOriginOf(card, facts, history);
    if (forge.isEmpty()) {
        return rules::Match::Unknown;
    }
    return spec.origins.contains(forge) ? rules::Match::Yes : rules::Match::No;
}

/// `ValidCause$` on an enters-(un)tapped line (T6), judged from the origin zone and who controlled the cause.
rules::Match enterCauseMatches(const rules::ReplacementSpec &spec,
                               const Server_Card *card,
                               const rules::CardFacts &facts,
                               bool causeControllerIsHolder,
                               const rules::TurnHistory *history = nullptr)
{
    if (spec.enterTapped.causes.isEmpty()) {
        return rules::Match::Yes;
    }
    return rules::ReplacementSpec::matchEnterCause(spec.enterTapped.causes, forgeOriginOf(card, facts, history),
                                                   facts.typesKnown && facts.types.contains(QStringLiteral("Land")),
                                                   causeControllerIsHolder);
}

/// T6: the `Origin$`/`ValidCause$` gate on a self enters-tapped line: No when it cannot apply to this entry,
/// Unknown when the move's cause is not tracked (the caller keeps the line manual).
enum class EnterLineGate
{
    Yes,
    No,
    Unknown,
};

/// False when an enter choice is certainly not for this entry ("escapes with your choice of ..." on a card cast from
/// a hand).
bool choiceMayApply(const rules::EtbChooseSpec &spec, const rules::CardFacts &facts)
{
    return spec.gate.isEmpty() || rules::ValidSelector::parse(spec.gate).matches(facts) != rules::Match::No;
}

EnterLineGate selfEnterLineGate(const rules::ReplacementSpec &spec,
                                const Server_Card *card,
                                const rules::CardFacts &facts,
                                const rules::TurnHistory *history)
{
    rules::Match m = rules::Match::Yes;
    if (!spec.origins.isEmpty() && !spec.origins.contains(QStringLiteral("Any"))) {
        const QString origin = forgeOriginOf(card, facts, history);
        m = origin.isEmpty() ? rules::Match::Unknown
                             : (spec.origins.contains(origin) ? rules::Match::Yes : rules::Match::No);
    }
    // The holder of a self line is the entering card itself: its controller is the cause's controller.
    const rules::Match cause = enterCauseMatches(spec, card, facts, true, history);
    if (cause == rules::Match::No) {
        return EnterLineGate::No;
    }
    if (cause == rules::Match::Unknown) {
        m = rules::Match::Unknown;
    }
    if (m == rules::Match::No) {
        return EnterLineGate::No;
    }
    return m == rules::Match::Unknown ? EnterLineGate::Unknown : EnterLineGate::Yes;
}

bool entersTappedByLine(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        const QList<Server_Player *> &live,
                        const Server_Card *card,
                        const Server_Player *controller,
                        const QSet<const Server_Card *> &entering,
                        bool *tappedUnknown = nullptr,
                        const std::function<rules::CardFacts(const Server_Player *, const Server_Card *)> &factsFn = {},
                        QList<int> *selfExileIds = nullptr)
{
    const std::shared_ptr<const rules::TurnHistory> enterHistory = serverrules::turnHistoryFor(game);
    bool found = false;
    for (Server_Player *holderPlayer : live) {
        // A permanent's line works from the battlefield, or from the command zone when it says `ActiveZones$ Command`
        // (a commander's global replacement).
        QList<Server_Card *> holders;
        for (const char *zoneName : {ZoneNames::TABLE, ZoneNames::COMMAND}) {
            Server_CardZone *zone = holderPlayer->getZones().value(zoneName);
            if (zone) {
                holders.append(zone->getCards());
            }
        }
        for (const Server_Card *holder : holders) {
            if (holder == card || entering.contains(holder) || !serverrules::exists(holder) || holder->getFaceDown() ||
                holder->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *holderFace = serverrules::printedFaceOf(library, holder);
            if (!holderFace || holderFace->replacements.isEmpty()) {
                continue;
            }
            bool hasEntersTappedLine = false;
            for (const rules::ScriptAbility &r : holderFace->replacements) {
                if (rules::cachedReplacementSpec(*holderFace, r).kind == rules::ReplacementSpec::EntersTappedLine) {
                    hasEntersTappedLine = true;
                    break;
                }
            }
            if (!hasEntersTappedLine) {
                continue;
            }
            const ExistingLossResult holderLoss = existingCardLoss(game, library, holder, entering);
            if (holderLoss.kind == AbilityLossKind::Lost || holderLoss.losesIntrinsic) {
                continue;
            }
            for (const rules::ScriptAbility &r : holderFace->replacements) {
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*holderFace, r);
                if (spec.kind != rules::ReplacementSpec::EntersTappedLine || !holderStateHolds(spec, holder) ||
                    !holderZoneActive(spec, holder)) {
                    continue;
                }
                // The line's `OppCtrl` / `YouCtrl` is its holder's controller, not the entering card's.
                const rules::CardFacts facts =
                    factsFn ? factsFn(holderPlayer, holder)
                            : serverrules::factsOf(library, card, controller == holderPlayer, card == holder);
                rules::Match gate = originMatches(spec, card, facts, enterHistory.get());
                const rules::Match cause =
                    enterCauseMatches(spec, card, facts, controller == holderPlayer, enterHistory.get());
                if (gate == rules::Match::No || cause == rules::Match::No) {
                    continue;
                }
                if (cause == rules::Match::Unknown) {
                    gate = rules::Match::Unknown;
                }
                rules::Match m = spec.entersTappedValid.matches(facts);
                if (gate == rules::Match::Unknown && m != rules::Match::No) {
                    m = rules::Match::Unknown;
                }
                if (holderLoss.kind == AbilityLossKind::Unknown || holderLoss.intrinsicUncertain) {
                    if (m != rules::Match::No && tappedUnknown) {
                        *tappedUnknown = true;
                    }
                    continue;
                }
                if (m == rules::Match::Yes) {
                    found = true;
                } else if (m == rules::Match::Unknown && tappedUnknown) {
                    *tappedUnknown = true;
                }
            }
        }
    }
    // An Effect's line (`ActiveZones$` absent or Command) works while the Effect lasts, e.g. "permanents enter tapped
    // this turn" (Due Respect, Cone of Cold).
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(game, library)) {
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*source.face, r);
            if (spec.kind != rules::ReplacementSpec::EntersTappedLine || !holderStateHolds(spec, source.card)) {
                continue;
            }
            const rules::CardFacts facts =
                factsFn ? factsFn(source.controller, source.card)
                        : serverrules::factsOf(library, card, controller == source.controller, card == source.card);
            rules::CardFacts judged = facts;
            // The Effect's remembered set is what `<selector>.IsRemembered` reads.
            judged.rememberedKnown = true;
            judged.isRemembered = source.remembered.contains(card);
            rules::Match gate = originMatches(spec, card, judged, enterHistory.get());
            const rules::Match cause =
                enterCauseMatches(spec, card, judged, controller == source.controller, enterHistory.get());
            if (gate == rules::Match::No || cause == rules::Match::No) {
                continue;
            }
            if (cause == rules::Match::Unknown) {
                gate = rules::Match::Unknown;
            }
            rules::Match m = spec.entersTappedValid.matches(judged);
            if (gate == rules::Match::Unknown && m != rules::Match::No) {
                m = rules::Match::Unknown;
            }
            if (m == rules::Match::Yes) {
                found = true;
                if (selfExileIds && spec.entersTappedSelfExile) {
                    selfExileIds->append(source.effectId);
                }
            } else if (m == rules::Match::Unknown && tappedUnknown) {
                *tappedUnknown = true;
            }
        }
    }
    return found;
}

bool entersUntappedByLine(
    Server_Game *game,
    const rules::CardScriptLibrary &library,
    const QList<Server_Player *> &live,
    const Server_Card *card,
    const Server_Player *controller,
    const QSet<const Server_Card *> &entering,
    bool &unreadable,
    const std::function<rules::CardFacts(const Server_Player *, const Server_Card *)> &factsFn = {})
{
    bool found = false;
    for (Server_Player *holderPlayer : live) {
        QList<Server_Card *> holders;
        for (const char *zoneName : {ZoneNames::TABLE, ZoneNames::COMMAND}) {
            Server_CardZone *zone = holderPlayer->getZones().value(zoneName);
            if (zone) {
                holders.append(zone->getCards());
            }
        }
        for (const Server_Card *holder : holders) {
            if (holder == card || entering.contains(holder) || !serverrules::exists(holder) || holder->getFaceDown() ||
                holder->isOfferedTrigger()) {
                continue;
            }
            const rules::CardFace *holderFace = serverrules::printedFaceOf(library, holder);
            if (!holderFace || holderFace->replacements.isEmpty()) {
                continue;
            }
            bool hasEntersUntappedLine = false;
            for (const rules::ScriptAbility &r : holderFace->replacements) {
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*holderFace, r);
                if (spec.kind == rules::ReplacementSpec::EntersUntappedLine ||
                    (spec.kind == rules::ReplacementSpec::Unsupported &&
                     rules::ReplacementSpec::isEntersUntappedShape(*holderFace, r))) {
                    hasEntersUntappedLine = true;
                    break;
                }
            }
            if (!hasEntersUntappedLine) {
                continue;
            }
            const ExistingLossResult holderLoss = existingCardLoss(game, library, holder, entering);
            if (holderLoss.kind == AbilityLossKind::Lost || holderLoss.losesIntrinsic) {
                continue;
            }
            for (const rules::ScriptAbility &r : holderFace->replacements) {
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*holderFace, r);
                if (spec.kind == rules::ReplacementSpec::EntersUntappedLine &&
                    (!holderStateHolds(spec, holder) || !holderZoneActive(spec, holder))) {
                    continue;
                }
                if (spec.kind != rules::ReplacementSpec::EntersUntappedLine) {
                    if (spec.kind == rules::ReplacementSpec::Unsupported &&
                        rules::ReplacementSpec::isEntersUntappedShape(*holderFace, r)) {
                        unreadable = true;
                    }
                    continue;
                }
                const rules::CardFacts facts =
                    factsFn ? factsFn(holderPlayer, holder)
                            : serverrules::factsOf(library, card, controller == holderPlayer, card == holder);
                const rules::Match m = spec.entersTappedValid.matches(facts);
                if (holderLoss.kind == AbilityLossKind::Unknown || holderLoss.intrinsicUncertain) {
                    if (m != rules::Match::No) {
                        unreadable = true;
                    }
                    continue;
                }
                if (m == rules::Match::Yes) {
                    found = true;
                } else if (m == rules::Match::Unknown) {
                    unreadable = true;
                }
            }
        }
    }
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(game, library)) {
        for (const rules::ScriptAbility &r : source.lines) {
            const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*source.face, r);
            if (spec.kind != rules::ReplacementSpec::EntersUntappedLine || !holderStateHolds(spec, source.card)) {
                if (spec.kind == rules::ReplacementSpec::Unsupported &&
                    rules::ReplacementSpec::isEntersUntappedShape(*source.face, r)) {
                    unreadable = true;
                }
                continue;
            }
            const rules::CardFacts facts =
                factsFn ? factsFn(source.controller, source.card)
                        : serverrules::factsOf(library, card, controller == source.controller, card == source.card);
            const rules::Match m = spec.entersTappedValid.matches(facts);
            if (m == rules::Match::Yes) {
                found = true;
            } else if (m == rules::Match::Unknown) {
                unreadable = true;
            }
        }
    }
    return found;
}

void refreshTokenMove(rules::TurnHistory &history, const rules::CardScriptLibrary &library, const Server_Card *token)
{
    const QPair<quintptr, int> identity{reinterpret_cast<quintptr>(token), token->getZoneChanges()};
    for (int i = history.moves.size() - 1; i >= 0; --i) {
        if (history.moves[i].token == identity) {
            rules::CardFacts facts = serverrules::factsOf(library, token, true);
            facts.tokenKnown = true;
            facts.isToken = true;
            history.moves[i].facts = facts;
            return;
        }
    }
}

bool selfEnterConditionHolds(const rules::ReplacementSpec::EnterTapped &et,
                             const rules::CardFace &face,
                             const rules::CardScriptLibrary &library,
                             const QList<Server_Player *> &live,
                             const Server_Game *game,
                             const Server_Player *controller,
                             const Server_Card *card,
                             const QSet<const Server_Card *> &enteringSet,
                             int activePlayerId,
                             const QHash<int, int> &lifeSpentByPlayer = {},
                             bool *unknown = nullptr)
{
    switch (et.mode) {
        case rules::ReplacementSpec::EnterTapped::Unconditional:
            return true;
        case rules::ReplacementSpec::EnterTapped::ConditionPresent: {
            int count = 0;
            bool unsure = false;
            for (Server_Player *otherPlayer : live) {
                Server_CardZone *otherTable = otherPlayer->getZones().value(ZoneNames::TABLE);
                for (Server_Card *other : otherTable ? otherTable->getCards() : QList<Server_Card *>()) {
                    if (enteringSet.contains(other) || other->isOfferedTrigger() || !serverrules::exists(other)) {
                        continue;
                    }
                    const rules::CardFacts facts =
                        serverrules::factsOf(library, other, otherPlayer == controller, other == card);
                    const rules::Match m = et.selector.matches(facts);
                    if (m == rules::Match::Unknown) {
                        unsure = true;
                        break;
                    }
                    if (m == rules::Match::Yes) {
                        ++count;
                    }
                }
                if (unsure) {
                    break;
                }
            }
            return !unsure && et.compare.test(count, et.compare.value);
        }
        case rules::ReplacementSpec::EnterTapped::ConditionOpponents: {
            int opponents = 0;
            for (Server_Player *p : live) {
                if (p != controller) {
                    ++opponents;
                }
            }
            return et.compare.test(opponents, et.compare.value);
        }
        case rules::ReplacementSpec::EnterTapped::ConditionLowestLife: {
            bool allHaveLife = !live.isEmpty();
            int lowest = 0;
            bool first = true;
            for (Server_Player *p : live) {
                if (!p->hasLifeCounter()) {
                    allHaveLife = false;
                    break;
                }
                const int life = p->getLifeTotal() - lifeSpentByPlayer.value(p->getPlayerId());
                lowest = first ? life : qMin(lowest, life);
                first = false;
            }
            return allHaveLife && et.compare.test(lowest, et.compare.value);
        }
        case rules::ReplacementSpec::EnterTapped::ConditionNotYourTurn:
            return controller && activePlayerId != controller->getPlayerId();
        case rules::ReplacementSpec::EnterTapped::ConditionStartingPlayerTurns: {
            if (!controller || !game) {
                return false;
            }
            const int turns = et.usesYourTurns ? game->getTurnsTaken(controller->getPlayerId()) : 0;
            const bool starting = game->getStartingPlayer() == controller->getPlayerId();
            const int value = turns + (starting ? et.startingValue : et.otherwiseValue);
            return et.compare.test(value, et.compare.value);
        }
        case rules::ReplacementSpec::EnterTapped::ConditionSVar: {
            if (!controller || !game) {
                if (unknown) {
                    *unknown = true;
                }
                return false;
            }
            rules::BoardView board = serverrules::buildBoard(live, library, controller, card,
                                                             serverrules::anyTypeChangingStatic(live, library));
            board.yourTurn = activePlayerId == controller->getPlayerId();
            board.yourTurns = game->getTurnsTaken(controller->getPlayerId());
            board.startingPlayer = game->getStartingPlayer() == controller->getPlayerId();
            if (card->getXPaid() >= 0) {
                board.xPaid = card->getXPaid();
            }
            const rules::CountExpr expr = rules::CountExpr::parseAmount(face.svars.value(et.checkSvar), face.svars);
            const std::optional<int> value = expr.evaluate(board);
            if (!value) {
                if (unknown) {
                    *unknown = true;
                }
                return false;
            }
            return et.compare.test(*value, et.compare.value);
        }
        case rules::ReplacementSpec::EnterTapped::UnlessPayLife:
        case rules::ReplacementSpec::EnterTapped::UnlessReveal:
        case rules::ReplacementSpec::EnterTapped::UnlessRevealOrControl:
            return false;
    }
    return false;
}

struct TapOrderState
{
    bool tapped = false;
    int lifePaid = 0;
    bool revealed = false;
};

struct TapOrderLine
{
    enum class Kind
    {
        SelfTapped,
        SelfUnlessLife,
        SelfUnlessReveal,
        ExtTapped,
        ExtUntapped,
        ExtUntappedUnreadable,
    };
    int rankClass = 0; ///< CR 616.1a: self-replacements (0) apply before external ones (1)
    Kind kind = Kind::SelfTapped;
    QString key;
    int lifeCost = 0;
    bool payOrReveal = false;
};

bool betterTapState(const TapOrderState &a, const TapOrderState &b)
{
    const bool untapOk = !a.tapped || b.tapped;
    const bool lifeOk = a.lifePaid <= b.lifePaid;
    const bool revealOk = !a.revealed || b.revealed;
    return untapOk && lifeOk && revealOk;
}

effectsupport::OrderResult<TapOrderState> runTapOrder(const TapOrderState &start, const QList<TapOrderLine> &lines)
{
    return effectsupport::orderReplacements(
        start, lines,
        [](const TapOrderState &, const TapOrderLine &line) {
            return line.kind == TapOrderLine::Kind::ExtUntappedUnreadable ? effectsupport::Applicability::Unknown
                                                                          : effectsupport::Applicability::Yes;
        },
        [](TapOrderState state, const TapOrderLine &line) {
            switch (line.kind) {
                case TapOrderLine::Kind::SelfTapped:
                case TapOrderLine::Kind::ExtTapped:
                    state.tapped = true;
                    break;
                case TapOrderLine::Kind::ExtUntapped:
                    state.tapped = false;
                    break;
                case TapOrderLine::Kind::SelfUnlessLife:
                    if (line.payOrReveal) {
                        state.lifePaid += line.lifeCost;
                    } else {
                        state.tapped = true;
                    }
                    break;
                case TapOrderLine::Kind::SelfUnlessReveal:
                    if (line.payOrReveal) {
                        state.revealed = true;
                    } else {
                        state.tapped = true;
                    }
                    break;
                case TapOrderLine::Kind::ExtUntappedUnreadable:
                    break;
            }
            return state;
        },
        betterTapState,
        [](const TapOrderState &s) {
            return QStringLiteral("%1:%2:%3").arg(s.tapped ? 1 : 0).arg(s.lifePaid).arg(s.revealed ? 1 : 0);
        },
        [](const TapOrderLine &line) { return line.key; });
}

/// S2a2: the amount a `PutCounter | ETB$ True` enter line puts, read from the count expressions against what the
/// Effect knows: the cards it remembers and the number it was given (`SetChosenNumber$`).
std::optional<int> enterCounterAmount(const serverrules::EffectReplacementSource &source,
                                      const QString &raw,
                                      const rules::CardScriptLibrary &library,
                                      Server_Player *controller)
{
    rules::BoardView board;
    board.chosenNumber = source.chosenNumber;
    QList<rules::CardFacts> remembered;
    for (const Server_Card *card : source.remembered) {
        rules::CardFacts facts =
            serverrules::factsOf(library, card, card->getZone() && card->getZone()->getPlayer() == controller);
        if (card->getFaceDown()) {
            facts.typesKnown = false;
            facts.powerKnown = false;
            facts.cmcKnown = false;
        }
        remembered.append(facts);
    }
    board.remembered = remembered;
    board.rememberedAmount = static_cast<int>(source.remembered.size());
    return rules::CountExpr::parseAmount(raw, source.face->svars).evaluate(board);
}

/// The keywords and `staticAbilities$` of an Animate follow-up become one permanent buff on @p card (the animation
/// lasts until the card leaves the battlefield, like the Animate handler's `Duration$ Permanent`).
void applyEnterAnimate(Server_Game *game,
                       Server_Player *controller,
                       Server_Card *card,
                       const QStringList &keywords,
                       const QStringList &statics,
                       QList<ResolveUndoStep> *undoSteps)
{
    if (keywords.isEmpty() && statics.isEmpty()) {
        return;
    }
    EndOfTurnBuff buff;
    buff.targetPlayerId = controller->getPlayerId();
    buff.targetCardId = card->getId();
    buff.targetCard = card;
    buff.targetZoneChanges = card->getZoneChanges();
    buff.sourceName = card->getName();
    buff.addKeywords = keywords;
    buff.addStatics = statics;
    if (!statics.isEmpty()) {
        buff.grantProviderId = card->getProviderId();
    }
    buff.duration = serverrules::Duration::permanent();
    game->addEotBuffs({buff});
    if (undoSteps) {
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::EotBuff;
        step.playerId = controller->getPlayerId();
        step.cardId = card->getId();
        step.addedBuffs = {buff};
        undoSteps->append(step);
    }
    serverrules::invalidateActiveEvalCache(game);
}

/// Taps @p card for an enter line that taps after another modifier, recording the undo when the caller keeps one.
void applyEnterTap(Server_Player *controller,
                   Server_Card *card,
                   GameEventStorage &ges,
                   QList<ResolveUndoStep> *undoSteps)
{
    if (card->getTapped()) {
        return;
    }
    ResolveUndoStep step;
    step.kind = ResolveUndoStep::Handler;
    step.handler = QStringLiteral("Tap");
    step.playerId = controller->getPlayerId();
    if (mutators::setCardTapped(controller, ges, card, true, true, undoSteps ? &step : nullptr) && undoSteps) {
        undoSteps->append(step);
    }
}

QString preMoveCardKey(const Server_Card *card)
{
    const int playerId =
        card && card->getZone() && card->getZone()->getPlayer() ? card->getZone()->getPlayer()->getPlayerId() : -1;
    return QStringLiteral("p%1c%2").arg(playerId).arg(card ? card->getId() : -1);
}

// CR 702.145b: a daybound permanent entering while it is night enters with its night face up. Empty when none.
QString nightEntryFaceOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (!game || !card || game->getDayTime() != Server_Game::DayTime::Night || card->getFaceDown() ||
        !card->getTokenScript().isEmpty() || !card->getCopyOf().isEmpty()) {
        return {};
    }
    const auto lookup = library.find(card->getName());
    if (!lookup) {
        return {};
    }
    for (const rules::CardFace &scriptFace : lookup.script->faces) {
        if (rules::DayNightKeywords::parse(scriptFace).nightbound) {
            return scriptFace.name;
        }
    }
    return {};
}

/// Turns the entering card to its night face before any enter replacement reads its characteristics.
void turnNightFaceUpOnEntry(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            Server_Player *controller,
                            Server_Card *card,
                            GameEventStorage &ges)
{
    Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!table || !table->getCards().contains(card)) {
        return;
    }
    const QString wanted = nightEntryFaceOf(game, library, card);
    if (wanted.isEmpty() || card->getActiveFace() == wanted) {
        return;
    }
    controller->setCardAttrHelper(ges, controller->getPlayerId(), table->getName(), card->getId(), AttrActiveFace,
                                  wanted);
    serverrules::invalidateActiveEvalCache(game);
}

const rules::CardFace *
projectedFaceOf(const rules::CardScriptLibrary &library, const PreMoveEnterItem &item, const EnterPlan &plan)
{
    if (plan.faceDown) {
        return nullptr;
    }
    if (!plan.chosenCopyName.isEmpty()) {
        const auto lookup = library.find(plan.chosenCopyName);
        return lookup ? &lookup.script->faces[lookup.face] : nullptr;
    }
    if (!plan.tokenScript.isEmpty()) {
        const auto token = library.findToken(plan.tokenScript);
        return token ? &token->faces[0] : nullptr;
    }
    if (!item.card) {
        return nullptr;
    }
    if (plan.initialFace.isEmpty()) {
        // What the card is now, so a prototyped spell or a copy of one enters as that (CR 614.12, 718.3b).
        return serverrules::printedFaceOf(library, item.card);
    }
    const serverrules::FaceChoice choice = serverrules::chooseFace(library, item.card, plan.initialFace);
    return choice ? &choice.script->faces[choice.face] : nullptr;
}

const rules::CardFace *findStoredCopySourceFace(const rules::CardScriptLibrary &library, const EnterPlan &plan)
{
    if (!plan.copySourceCard.isEmpty()) {
        if (plan.token && !plan.tokenScript.isEmpty() && plan.copyCount <= 1) {
            if (const auto tok = library.findToken(plan.tokenScript)) {
                return &tok->faces[0];
            }
        }
        if (const auto lookup = library.find(plan.copySourceCard)) {
            for (const rules::CardFace &f : lookup.script->faces) {
                if (f.name == plan.copySourceFace) {
                    return &f;
                }
            }
            return &lookup.script->faces[lookup.face];
        }
    }
    if (!plan.copySourceFace.isEmpty()) {
        if (const auto lookup = library.find(plan.copySourceFace)) {
            return &lookup.script->faces[lookup.face];
        }
    }
    return nullptr;
}

QList<std::pair<QString, QString>> revealCandidates(const rules::CardScriptLibrary &library,
                                                    Server_Player *controller,
                                                    const rules::ValidSelector &selector)
{
    QList<std::pair<QString, QString>> choices;
    Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
    for (Server_Card *handCard : hand ? hand->getCards() : QList<Server_Card *>()) {
        const rules::CardFacts facts = serverrules::factsOf(library, handCard, true);
        const rules::Match m = selector.matches(facts);
        if (m == rules::Match::Yes || (m == rules::Match::Unknown && facts.typesKnown)) {
            choices.append({QStringLiteral("reveal:%1").arg(handCard->getId()),
                            QStringLiteral("Reveal %1").arg(handCard->getName())});
        }
    }
    return choices;
}

/// "or choose a matching permanent you control" (Behold, "unless you revealed one or control one"): with one already
/// on the battlefield there is nothing to ask, since the free choice is always taken.
bool controlsMatching(const rules::CardScriptLibrary &library,
                      const Server_Player *controller,
                      const rules::ValidSelector &selector)
{
    const Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
    for (const Server_Card *permanent : table ? table->getCards() : QList<Server_Card *>()) {
        if (!serverrules::exists(permanent) || permanent->isOfferedTrigger() || permanent->getFaceDown()) {
            continue;
        }
        if (selector.matches(serverrules::factsOf(library, permanent, true)) == rules::Match::Yes) {
            return true;
        }
    }
    return false;
}

rules::CardFacts projectedFactsOf(const rules::CardScriptLibrary &library,
                                  const PreMoveEnterItem &item,
                                  const EnterPlan &plan,
                                  const rules::CardFace *face,
                                  bool youControl,
                                  bool isSource,
                                  const Server_Card *holder = nullptr)
{
    rules::CardFacts facts;
    if (holder) {
        facts.sourceChosenKnown = true;
        facts.sourceChosenType = holder->getChosenType();
        facts.sourceChosenColor = holder->getChosenColor();
    } else if (isSource && !plan.chosenValues.isEmpty()) {
        facts.sourceChosenKnown = true;
        for (const auto &[isColor, val] : plan.chosenValues) {
            if (isColor) {
                facts.sourceChosenColor = val;
            } else {
                facts.sourceChosenType = val;
            }
        }
    }
    facts.youControl = youControl;
    facts.isSource = isSource;
    facts.tapped = plan.tapDecided ? plan.finalTapped : plan.effectTapped;
    facts.tokenKnown = true;
    facts.isToken = plan.token;
    facts.offBattlefield = false;
    facts.countersKnown = true;
    for (auto it = plan.effectCounters.cbegin(); it != plan.effectCounters.cend(); ++it) {
        if (it.value() > 0) {
            const QString forge = it.key() == QLatin1String("+1/+1")   ? QStringLiteral("P1P1")
                                  : it.key() == QLatin1String("-1/-1") ? QStringLiteral("M1M1")
                                                                       : it.key().toUpper();
            facts.counters[forge] += it.value();
        }
    }
    if (plan.faceDown) {
        facts.nameless = true;
        facts.typesKnown = true;
        facts.types = {QStringLiteral("Creature")};
        facts.cmcKnown = true;
        facts.manaCostKnown = true;
        facts.colorsKnown = true;
        facts.powerKnown = true;
        facts.power = 2;
        facts.toughness = 2;
        return facts;
    }
    if (face) {
        facts.typesKnown = true;
        facts.types = face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        facts.colorsKnown = rules::faceColors(face->colors, face->manaCost, facts.colors);
        if (rules::keywordsHaveDevoid(face->keywords)) {
            facts.colorsKnown = true;
            facts.colors.clear();
        }
        facts.cmcKnown = true;
        facts.cmc = rules::ManaCost::parse(face->manaCost).manaValue();
        facts.manaCostKnown = true;
        facts.manaCost = face->manaCost;
        facts.keywordsKnown = true;
        facts.keywords = face->keywords;
        int p = 0;
        int t = 0;
        if (face->basePowerToughness(p, t)) {
            facts.powerKnown = true;
            facts.power = p;
            facts.toughness = t;
        }
        if (item.token && (!item.tokenChosenType.isEmpty() || !item.tokenChosenColor.isEmpty())) {
            // The chosen creature type joins the script's type line, the chosen colour replaces its colours.
            serverrules::applyTokenChosenFacts(
                item.tokenChosenType.isEmpty() ? QString() : face->types + QLatin1Char(' ') + item.tokenChosenType,
                item.tokenChosenColor, facts);
        }
        if (!plan.copySourceFace.isEmpty()) {
            if (const rules::CardFace *copySrc = findStoredCopySourceFace(library, plan)) {
                const rules::EtbCopySpec copySpec = rules::EtbCopySpec::parse(*copySrc);
                CardRulesState::CopyMods mods;
                mods.addTypes = copySpec.clone.addTypes;
                mods.removeCardTypes = copySpec.clone.removeCardTypes;
                mods.removeSubTypes = copySpec.clone.removeSubTypes;
                mods.setsCreatureTypes = copySpec.clone.setsCreatureTypes;
                mods.creatureTypes = copySpec.clone.setCreatureTypes;
                mods.nonLegendary = copySpec.clone.nonLegendary;
                mods.applyToTypes(facts.types);
                if (copySpec.clone.setsColor) {
                    facts.colorsKnown = true;
                    facts.colors = copySpec.clone.setColors;
                }
                for (const QString &color : copySpec.clone.addColors) {
                    facts.colorsKnown = true;
                    if (!facts.colors.contains(color)) {
                        facts.colors.append(color);
                    }
                }
                for (const QString &kw : copySpec.clone.addKeywords) {
                    if (!facts.keywords.contains(kw)) {
                        facts.keywords.append(kw);
                    }
                }
                if (facts.powerKnown) {
                    if (copySpec.clone.setsPower) {
                        facts.power = copySpec.clone.setPower;
                    }
                    if (copySpec.clone.setsToughness) {
                        facts.toughness = copySpec.clone.setToughness;
                    }
                }
            }
        }
        const bool creature = facts.types.contains(QLatin1String("Creature")) ||
                              facts.types.contains(QLatin1String("Kindred")) ||
                              facts.types.contains(QLatin1String("Tribal"));
        for (const QString &keyword : facts.keywords) {
            facts.changeling = facts.changeling || (creature && keyword.trimmed() == QLatin1String("Changeling"));
        }
        const serverrules::CardPublicIdentity enteringIdentity = serverrules::publicIdentityOf(item.card);
        if (plan.chosenCopyName.isEmpty() && !enteringIdentity.faceDown && !enteringIdentity.name.isEmpty()) {
            facts.nameKnown = true;
            facts.name = library.realName(enteringIdentity.name);
        }
    } else if (plan.token) {
        facts.cmcKnown = true;
        facts.manaCostKnown = true;
    }
    if (item.card) {
        facts.kickedKnown = item.card->getTimesKicked() >= 0;
        facts.kicked = item.card->getTimesKicked() > 0;
        facts.timesKicked = qMax(0, item.card->getTimesKicked());
        facts.extraCostRepeatedKnown = item.card->getTimesCostRepeated() >= 0;
        facts.extraCostRepeated = item.card->getTimesCostRepeated() > 0;
        facts.solvedKnown = true;
        facts.solved = item.card->isSolved();
        // T6U-CAST-FLAGS: the server never offers the teamwork additional cost, so a cast it saw was not cast
        // that way; an escape is a graveyard cast of a card with the Escape ability (CR 702.138b).
        const QString castFrom =
            !item.card->getEnteredCastFrom().isEmpty() ? item.card->getEnteredCastFrom() : item.card->getCastFromZone();
        if (!castFrom.isEmpty()) {
            const std::optional<bool> teamwork = rules::teamworkPaid(facts.keywords, item.card->getTeamwork());
            facts.teamworkKnown = teamwork.has_value();
            facts.teamwork = teamwork.value_or(false);
            facts.escapedKnown = true;
            bool hasEscape = false;
            for (const QString &keyword : facts.keywords) {
                hasEscape = hasEscape || keyword.startsWith(QLatin1String("Escape"));
            }
            facts.escaped = hasEscape && castFrom == QLatin1String(ZoneNames::GRAVE);
        }
        facts.evokedKnown = true;
        facts.evoked = item.card->isEvoked();
        facts.blitzedKnown = true;
        facts.blitzed = item.card->isBlitzed();
        facts.dashedKnown = true;
        facts.dashed = item.card->isDashed();
        facts.impendedKnown = true;
        facts.impended = item.card->isImpended();
        facts.warpedKnown = true;
        facts.warped = item.card->isWarped();
        facts.webSlingedKnown = true;
        facts.webSlinged = item.card->isWebSlinged();
        facts.surgedKnown = true;
        facts.surged = item.card->isSurged();
        facts.castFromKnown = !item.card->getCastFromZone().isEmpty();
        facts.castFromZone = item.card->getCastFromZone();
        facts.commanderKnown = true;
        facts.isCommander = item.card->isCommander();
    }
    return facts;
}

rules::CardFacts
baseBattlefieldFactsOf(const rules::CardScriptLibrary &library, const Server_Card *card, const rules::CardFace *face)
{
    rules::CardFacts facts;
    facts.sourceChosenKnown = true;
    facts.sourceChosenType = card->getChosenType();
    facts.sourceChosenColor = card->getChosenColor();
    facts.youControl = true;
    facts.isSource = true;
    facts.tapped = card->getTapped();
    facts.offBattlefield = false;
    facts.countersKnown = true;
    for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
        const QString type = card->getCounterType(it.key());
        if (it.value() > 0 && type.isEmpty()) {
            facts.countersKnown = false;
        }
        if (!type.isEmpty() && it.value() > 0) {
            const QString forge = type == QLatin1String("+1/+1")   ? QStringLiteral("P1P1")
                                  : type == QLatin1String("-1/-1") ? QStringLiteral("M1M1")
                                                                   : type.toUpper();
            facts.counters[forge] += it.value();
        }
    }
    if (!card->getTokenScript().isEmpty() || card->getDestroyOnZoneChange()) {
        facts.tokenKnown = true;
        facts.isToken = true;
        if (!card->getTokenScript().isEmpty()) {
            facts.cmcKnown = true;
            facts.manaCostKnown = true;
        }
    } else if (face) {
        facts.tokenKnown = true;
    }
    if (card->getFaceDown()) {
        facts.nameless = true;
        facts.typesKnown = true;
        facts.types = {QStringLiteral("Creature")};
        facts.cmcKnown = true;
        facts.manaCostKnown = true;
        facts.colorsKnown = true;
        facts.powerKnown = true;
        facts.power = 2;
        facts.toughness = 2;
        return facts;
    }
    if (face) {
        facts.typesKnown = true;
        facts.types = face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        card->getCopyMods().applyToTypes(facts.types);
        facts.colorsKnown = rules::faceColors(face->colors, face->manaCost, facts.colors);
        if (card->getCopyMods().setsColor) {
            facts.colorsKnown = true;
            facts.colors = card->getCopyMods().colors;
        }
        for (const QString &color : card->getCopyMods().addColors) {
            facts.colorsKnown = true;
            if (!facts.colors.contains(color)) {
                facts.colors.append(color);
            }
        }
        if (rules::keywordsHaveDevoid(face->keywords)) {
            facts.colorsKnown = true;
            facts.colors.clear();
        }
        const bool noManaCost = card->getCopyMods().noManaCost; // an Embalm token (CR 702.128a): mana value 0
        facts.cmcKnown = true;
        facts.cmc = noManaCost ? 0 : rules::ManaCost::parse(face->manaCost).manaValue();
        facts.manaCostKnown = true;
        facts.manaCost = noManaCost ? QString() : face->manaCost;
        if (!card->getTokenScript().isEmpty() && card->getCopyOf().isEmpty()) {
            serverrules::applyTokenChosenFacts(card->getTokenTypes(), card->getColor(), facts);
        }
        facts.keywordsKnown = true;
        facts.keywords = face->keywords;
        for (const QString &kw : card->getCopyMods().addKeywords) {
            if (!facts.keywords.contains(kw)) {
                facts.keywords.append(kw);
            }
        }
        int p = 0;
        int t = 0;
        if (face->basePowerToughness(p, t)) {
            serverrules::applyCopyPt(card, p, t);
            facts.powerKnown = true;
            facts.power = p;
            facts.toughness = t;
        }
        const bool creature = facts.types.contains(QLatin1String("Creature")) ||
                              facts.types.contains(QLatin1String("Kindred")) ||
                              facts.types.contains(QLatin1String("Tribal"));
        for (const QString &keyword : facts.keywords) {
            facts.changeling = facts.changeling || (creature && keyword.trimmed() == QLatin1String("Changeling"));
        }
        const QString effectName = serverrules::nameInEffect(library, card);
        const serverrules::CardPublicIdentity enteringIdentity = serverrules::publicIdentityOf(card);
        if (!effectName.isEmpty()) {
            facts.nameKnown = true;
            facts.name = effectName;
        } else if (card->getCopyOf().isEmpty() && !enteringIdentity.faceDown && !enteringIdentity.name.isEmpty()) {
            facts.nameKnown = true;
            facts.name = library.realName(enteringIdentity.name);
        }
    }
    facts.kickedKnown = card->getTimesKicked() >= 0;
    facts.kicked = card->getTimesKicked() > 0;
    facts.timesKicked = qMax(0, card->getTimesKicked());
    facts.extraCostRepeatedKnown = card->getTimesCostRepeated() >= 0;
    facts.extraCostRepeated = card->getTimesCostRepeated() > 0;
    facts.solvedKnown = true;
    facts.solved = card->isSolved();
    facts.evokedKnown = true;
    facts.evoked = card->isEvoked();
    facts.blitzedKnown = true;
    facts.blitzed = card->isBlitzed();
    facts.dashedKnown = true;
    facts.dashed = card->isDashed();
    facts.impendedKnown = true;
    facts.impended = card->isImpended();
    facts.warpedKnown = true;
    facts.warped = card->isWarped();
    facts.webSlingedKnown = true;
    facts.webSlinged = card->isWebSlinged();
    facts.surgedKnown = true;
    facts.surged = card->isSurged();
    const QString castZone =
        !card->getEnteredCastFrom().isEmpty() ? card->getEnteredCastFrom() : card->getCastFromZone();
    facts.castFromKnown = !castZone.isEmpty();
    facts.castFromZone = castZone;
    if (!castZone.isEmpty()) {
        // T6U-CAST-FLAGS: the server never offers the teamwork additional cost, so a cast it saw was not cast
        // that way; an escape is a graveyard cast of a card with the Escape ability (CR 702.138b).
        const std::optional<bool> teamwork = rules::teamworkPaid(facts.keywords, card->getTeamwork());
        facts.teamworkKnown = teamwork.has_value();
        facts.teamwork = teamwork.value_or(false);
        facts.escapedKnown = true;
        bool hasEscape = false;
        for (const QString &keyword : facts.keywords) {
            hasEscape = hasEscape || keyword.startsWith(QLatin1String("Escape"));
        }
        facts.escaped = hasEscape && castZone == QLatin1String(ZoneNames::GRAVE);
    }
    facts.manaSpent = card->getManaSpent();
    facts.commanderKnown = true;
    facts.isCommander = card->isCommander();
    return facts;
}

struct EnterLookahead
{
    rules::CardFacts facts;
    AbilityLossKind abilityLoss = AbilityLossKind::None;
    bool losesIntrinsic = false;
    bool typesUncertain = false;
    bool intrinsicLossUncertain = false;
    bool colorsUncertain = false;
    QString uncertaintyReason;

    [[nodiscard]] bool losesOwnEtbAbilities() const
    {
        return abilityLoss == AbilityLossKind::Lost || losesIntrinsic;
    }

    [[nodiscard]] bool abilityLossUncertain() const
    {
        return !losesOwnEtbAbilities() && (abilityLoss == AbilityLossKind::Unknown || intrinsicLossUncertain);
    }
};

rules::CardFacts holderFactsForLookahead(const EnterLookahead &lookahead,
                                         const rules::CardScriptLibrary &library,
                                         const Server_Player *controller,
                                         const Server_Player *holderPlayer,
                                         const Server_Card *selfCard,
                                         const Server_Card *holder)
{
    rules::CardFacts f = lookahead.facts;
    f.youControl = (controller == holderPlayer);
    f.isSource = (selfCard && selfCard == holder);
    f.sourceAttachedTo = (holder && selfCard && holder->getParentCard() == selfCard);
    if (holder) {
        f.sourceChosenKnown = true;
        f.sourceChosenType = holder->getChosenType();
        f.sourceChosenColor = holder->getChosenColor();
        const rules::CardFacts src = serverrules::factsOf(library, holder, false, true);
        f.sourceNameRef = {};
        serverrules::fillNameRefFromFacts(src, f.sourceNameRef);
        f.sourceTypeRef.known = src.typesKnown;
        f.sourceTypeRef.typesMutable = src.typesMutable;
        f.sourceTypeRef.changeling = src.changeling;
        f.sourceTypeRef.types = src.types;
    }
    return f;
}

rules::BoardView buildLookaheadBoard(Server_Game *game,
                                     const rules::CardScriptLibrary &library,
                                     const QList<Server_Player *> &players,
                                     const Server_Player *sourceController,
                                     const Server_Card *sourceCard,
                                     bool sourceIsEntering,
                                     const Server_Player *enteringController,
                                     const Server_Card *selfCard,
                                     const rules::CardFacts &selfFacts,
                                     const QSet<const Server_Card *> &excluded,
                                     bool boardTypesMutable)
{
    rules::BoardView board;
    if (game) {
        board.yourTurn = sourceController && game->getActivePlayer() == sourceController->getPlayerId();
        board.commanderCasts = sourceController ? serverrules::commanderCastCount(sourceController) : std::nullopt;
        if (game->getAutomateCardEffects()) {
            board.turnHistory = serverrules::turnHistoryFor(game);
            board.viewerId = sourceController ? sourceController->getPlayerId() : -1;
            for (const Server_Player *player : players) {
                if (player != sourceController) {
                    board.opponentIds.append(player->getPlayerId());
                }
            }
        }
    }
    for (const Server_Player *player : players) {
        const bool mine = player == sourceController;
        if (sourceController && !mine) {
            board.allOpponentIds.append(player->getPlayerId());
        }
        if (const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE)) {
            for (const Server_Card *card : table->getCards()) {
                if (!serverrules::exists(card) || card == selfCard || excluded.contains(card)) {
                    continue;
                }
                rules::CardFacts facts =
                    serverrules::factsOf(library, card, mine, !sourceIsEntering && card == sourceCard,
                                         !sourceIsEntering && sourceCard && sourceCard->getParentCard() == card,
                                         sourceIsEntering ? nullptr : sourceCard);
                if (card->getFaceDown()) {
                    facts.typesKnown = false;
                    facts.types.clear();
                }
                facts.typesMutable = boardTypesMutable;
                if (boardTypesMutable) {
                    facts.sourceTypeRef.typesMutable = true;
                    facts.attachedHostTypeRef.typesMutable = true;
                }
                board.battlefield.append(facts);
                board.battlefieldControllers.append(player->getPlayerId());
            }
        }
        int handAdjust = 0;
        if (const Server_CardZone *hand = player->getZones().value(ZoneNames::HAND)) {
            if (selfCard && hand->getCards().contains(const_cast<Server_Card *>(selfCard))) {
                handAdjust = 1;
            }
            const int handSize = qMax(0, int(hand->getCards().size()) - handAdjust);
            if (mine) {
                board.yourHandSize = handSize;
            } else {
                board.oppHandSizes.append(handSize);
            }
        }
        if (const Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE)) {
            for (const Server_Card *card : grave->getCards()) {
                if (card == selfCard) {
                    continue;
                }
                rules::CardFacts facts =
                    serverrules::factsOf(library, card, mine, false, false, sourceIsEntering ? nullptr : sourceCard);
                facts.ownerKnown = true;
                facts.youOwn = mine;
                (mine ? board.yourGraveyard : board.oppGraveyards).append(facts);
            }
        }
        if (const Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE)) {
            for (const Server_Card *card : exile->getCards()) {
                if (card == selfCard) {
                    continue;
                }
                rules::CardFacts facts =
                    serverrules::factsOf(library, card, mine, false, false, sourceIsEntering ? nullptr : sourceCard);
                facts.ownerKnown = true;
                facts.youOwn = mine;
                if (card->getFaceDown()) {
                    facts.typesKnown = false;
                    facts.types.clear();
                    facts.cmcKnown = false;
                    facts.manaCostKnown = false;
                    facts.colorsKnown = false;
                }
                (mine ? board.yourExile : board.oppExiles).append(facts);
            }
            board.exileKnown = true;
        }
    }
    if (enteringController) {
        rules::CardFacts projected = selfFacts;
        projected.youControl = (enteringController == sourceController);
        projected.isSource = sourceIsEntering;
        projected.typesMutable = boardTypesMutable;
        board.battlefield.append(projected);
        board.battlefieldControllers.append(enteringController->getPlayerId());
    }
    serverrules::fillPlayerNumbers(board, players, sourceController);
    if (sourceIsEntering) {
        board.sourceCard = selfFacts;
        if (selfFacts.powerKnown) {
            board.sourcePower = selfFacts.power;
            board.sourceToughness = selfFacts.toughness;
        }
        if (selfFacts.countersKnown) {
            board.sourceCounters = selfFacts.counters;
        }
    } else if (sourceCard && !sourceCard->getFaceDown()) {
        const rules::CardFacts own = serverrules::factsOf(library, sourceCard, true, true);
        board.sourceCard = own;
        if (own.powerKnown) {
            board.sourcePower = own.power;
            board.sourceToughness = own.toughness;
        }
        if (own.countersKnown) {
            board.sourceCounters = own.counters;
        }
    }
    if (sourceCard) {
        // The cards imprinted on the source (`Count$ImprintedSize`, `Imprinted$CardManaCost`), read as facts.
        board.imprinted = serverrules::imprintedFacts(library, sourceCard, sourceController);
    }
    return board;
}

bool resolveLookaheadColors(bool all,
                            bool chosen,
                            const QStringList &colors,
                            const Server_Card *sourceCard,
                            const EnterPlan *plan,
                            bool isSelfEntering,
                            QStringList &out)
{
    if (all) {
        out = {QStringLiteral("White"), QStringLiteral("Blue"), QStringLiteral("Black"), QStringLiteral("Red"),
               QStringLiteral("Green")};
        return true;
    }
    if (chosen) {
        QString raw;
        if (isSelfEntering && plan && !plan->chosenValues.isEmpty()) {
            for (const auto &[isColor, val] : plan->chosenValues) {
                if (isColor) {
                    raw = val;
                }
            }
        } else if (sourceCard) {
            raw = sourceCard->getChosenColor();
        }
        raw = raw.trimmed();
        if (raw.isEmpty()) {
            return false;
        }
        QStringList parsed;
        for (const QString &part : raw.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString name = part.trimmed();
            if (name.isEmpty()) {
                continue;
            }
            const QString norm = name.left(1).toUpper() + name.mid(1).toLower();
            if (!parsed.contains(norm)) {
                parsed.append(norm);
            }
        }
        if (parsed.isEmpty()) {
            return false;
        }
        out = std::move(parsed);
        return true;
    }
    out = colors;
    return true;
}

/// Whether an entering permanent with @p face could change what a God's devotion line says about it other than by its
/// own mana cost: a line that raises devotion or could take such a line away, or one that changes the types of
/// anything but itself.
bool mayDisturbDevotionTypes(const rules::CardFace *face)
{
    return face && std::any_of(face->statics.cbegin(), face->statics.cend(), [](const rules::ScriptAbility &ability) {
               if ((ability.kind == QLatin1String("Mode") && ability.api == QLatin1String("Devotion")) ||
                   !ability.param(QStringLiteral("RemoveAllAbilities")).isEmpty()) {
                   return true;
               }
               return rules::changesTypes(ability) &&
                      ability.param(QStringLiteral("AffectedDefined")).trimmed() != QLatin1String("Self") &&
                      ability.param(QStringLiteral("Affected")).trimmed() != QLatin1String("Card.Self");
           });
}

/// The permanents of one player that count for a devotion, as boards that hold nothing else: as they are now, and with
/// the entering permanent on the battlefield.
struct DevotionLookahead
{
    rules::BoardView now;
    rules::BoardView after;
    bool changes = false; ///< the two boards differ, so a devotion may
};

/// @p entering is null when the entering permanent goes to another player.
DevotionLookahead devotionLookaheadOf(const rules::CardScriptLibrary &library,
                                      const Server_Player *player,
                                      const QSet<const Server_Card *> &excluded,
                                      const rules::CardFacts *entering)
{
    static const QRegularExpression coloured(QStringLiteral("[WUBRG]"));
    const auto counts = [](const rules::CardFacts &facts) {
        return !facts.manaCostKnown || facts.devotionBonus != 0 || facts.manaCost.contains(coloured);
    };
    const auto add = [player](rules::BoardView &board, const rules::CardFacts &facts) {
        board.battlefield.append(facts);
        board.battlefieldControllers.append(player->getPlayerId());
    };
    DevotionLookahead result;
    for (const Server_Card *card : serverrules::permanentsOf(player)) {
        if (card->getFaceDown()) {
            continue; // no mana cost (CR 708.2a)
        }
        const rules::CardFacts facts = serverrules::factsOf(library, card, true, false, false, nullptr, false);
        if (!counts(facts)) {
            continue;
        }
        add(result.now, facts);
        if (excluded.contains(card)) {
            result.changes = true;
        } else {
            add(result.after, facts);
        }
    }
    if (entering && counts(*entering)) {
        rules::CardFacts facts = *entering;
        facts.youControl = true;
        add(result.after, facts);
        result.changes = true;
    }
    return result;
}

/// CR 702.176a / 614.12: an impended permanent enters with its time counters, so the lookahead must already see them
/// (its creature-type loss reads `counters_GE1_TIME`). applyEtbCounters adds them later; only the plain-count lines
/// gated on `Card.Self+impended` are projected, and a type already present is left alone.
void projectImpendedEtbCounters(rules::CardFacts &facts, const rules::CardFace *face)
{
    if (!face || !facts.impendedKnown || !facts.impended || !facts.countersKnown) {
        return;
    }
    for (const QString &keyword : face->keywords) {
        const rules::EtbCounter etb = rules::EtbCounter::parse(keyword, face->svars);
        if (!etb.isValid() || etb.count <= 0 || !etb.countExpr.isEmpty() || !etb.checkSvar.isEmpty() ||
            !etb.adamant.isEmpty() || !etb.selfProps.contains(QLatin1String("impended"))) {
            continue;
        }
        const QString forge = etb.type.toUpper();
        if (facts.counters.value(forge) == 0) {
            facts.counters[forge] = etb.count;
        }
    }
}

EnterLookahead evaluateEnterLookahead(Server_Game *game,
                                      const rules::CardScriptLibrary &library,
                                      const Server_Player *controller,
                                      const Server_Card *selfCard,
                                      const rules::CardFace *face,
                                      const PreMoveEnterItem *preMoveItem,
                                      const EnterPlan *plan,
                                      const QSet<const Server_Card *> &enteringSet)
{
    EnterLookahead result;
    const bool faceDown = plan ? plan->faceDown : (selfCard && selfCard->getFaceDown());
    if (preMoveItem && plan) {
        result.facts = projectedFactsOf(library, *preMoveItem, *plan, face, true, true, nullptr);
    } else if (selfCard) {
        result.facts = baseBattlefieldFactsOf(library, selfCard, face);
    }
    projectImpendedEtbCounters(result.facts, face);
    if (!game || !controller) {
        return result;
    }

    const QList<Server_Player *> players = serverrules::livePlayers(game);
    const QString cardLabel = faceDown ? QStringLiteral("face-down permanent")
                                       : ((plan && !plan->displayName.isEmpty())
                                              ? plan->displayName
                                              : (selfCard ? selfCard->getName() : (face ? face->name : QString())));
    QSet<const Server_Card *> boardExcluded = enteringSet;
    if (selfCard) {
        boardExcluded.insert(selfCard);
    }

    auto makeFactsForSource = [&](const Server_Player *sourcePlayer, const Server_Card *sourceCard,
                                  bool sourceIsSelf) -> rules::CardFacts {
        rules::CardFacts f = result.facts;
        f.youControl = (controller == sourcePlayer);
        f.isSource = sourceIsSelf;
        f.sourceAttachedTo = (!sourceIsSelf && sourceCard && selfCard && sourceCard->getParentCard() == selfCard);
        if (sourceIsSelf && plan && !plan->chosenValues.isEmpty()) {
            f.sourceChosenKnown = true;
            for (const auto &[isColor, val] : plan->chosenValues) {
                if (isColor) {
                    f.sourceChosenColor = val;
                } else {
                    f.sourceChosenType = val;
                }
            }
        } else if (sourceCard) {
            f.sourceChosenKnown = true;
            f.sourceChosenType = sourceCard->getChosenType();
            f.sourceChosenColor = sourceCard->getChosenColor();
        }
        return f;
    };

    // Layer 4: Project existing continuous type/land-type changers (ignoring enteringSet) plus entering permanent's own
    // static type-changing abilities.
    struct TypeSource
    {
        const Server_Player *player = nullptr;
        const Server_Card *card = nullptr;
        const rules::CardFace *face = nullptr;
        bool isSelf = false;
        quint64 timestamp = 0;
    };
    QList<TypeSource> typeSources;
    serverrules::BoardEvalCache *evalCache = serverrules::activeEvalCache(game, library);
    if (evalCache) {
        serverrules::ensureStaticIndex(*evalCache);
        for (const serverrules::BoardEvalCache::StaticCardRef &ref : evalCache->cardsWithStatics) {
            if (boardExcluded.contains(ref.card) || !ref.printedFace) {
                continue;
            }
            typeSources.append({ref.player, ref.card, ref.printedFace, false, ref.card->getTimestamp()});
        }
    } else {
        for (const Server_Player *p : players) {
            for (const Server_Card *src : serverrules::permanentsOf(p)) {
                if (boardExcluded.contains(src) || src->getFaceDown()) {
                    continue;
                }
                if (const rules::CardFace *sFace = serverrules::printedFaceOf(library, src)) {
                    typeSources.append({p, src, sFace, false, src->getTimestamp()});
                }
            }
        }
    }
    if (face && !faceDown) {
        typeSources.append({controller, selfCard, face, true, std::numeric_limits<quint64>::max()});
    }
    std::stable_sort(typeSources.begin(), typeSources.end(),
                     [](const TypeSource &a, const TypeSource &b) { return a.timestamp < b.timestamp; });

    QList<serverrules::TypeGrantStep> grantSteps;
    // The grants but this card's own `AddType$ ChosenType` line (see below): what decides whether it keeps its
    // abilities.
    QList<serverrules::TypeGrantStep> otherSteps;
    const QStringList baseTypes = result.facts.types;
    const bool baseChangeling = result.facts.changeling;
    if (!result.facts.typesKnown) {
        result.typesUncertain = true;
    }
    // #3958: buildLookaheadBoard takes a God's types from the board as it is. They hold on the lookahead board too when
    // the God is settled now and its devotion, counted with the entering permanent and without what is left out, gives
    // the same answer. Devotion reads mana costs only, so just the permanents with a coloured symbol are looked at,
    // once per player.
    QHash<const Server_Player *, DevotionLookahead> devotions;
    const SettledTypeLine settledByDevotion = [&](const Server_Player *owner, const Server_Card *god,
                                                  const rules::CardFace &godFace, const rules::ScriptAbility &ability) {
        if ((!faceDown && mayDisturbDevotionTypes(face)) ||
            !serverrules::typeSettledByDevotion(ability, godFace.svars, god, owner, players, library)) {
            return false;
        }
        auto devotion = devotions.constFind(owner);
        if (devotion == devotions.cend()) {
            devotion = devotions.insert(owner, devotionLookaheadOf(library, owner, boardExcluded,
                                                                   owner == controller ? &result.facts : nullptr));
        }
        if (!devotion->changes) {
            return true; // a token, a land, another player's card
        }
        const rules::StaticCondition condition = serverrules::typeGrantOf(godFace, ability).condition;
        const auto gateOn = [&](const rules::BoardView &board) {
            return condition.evaluate(condition.measure(board, godFace.svars));
        };
        const rules::Match gate = gateOn(devotion->after);
        return gate != rules::Match::Unknown && gate == gateOn(devotion->now);
    };
    // Asked only once a line's condition has to be judged on the lookahead board; most entries have none.
    std::optional<bool> existingUncertainKnown;
    const auto existingUncertain = [&]() {
        if (!existingUncertainKnown) {
            existingUncertainKnown =
                anyExistingUncertainTypeChanger(players, library, boardExcluded, settledByDevotion);
        }
        return *existingUncertainKnown;
    };
    QList<SkippedTypeLine> skippedLines;

    for (const TypeSource &ts : typeSources) {
        for (const rules::ScriptAbility &ability : ts.face->statics) {
            if (!rules::changesTypes(ability) || !hasBattlefieldEffectZone(ability)) {
                continue;
            }
            bool removesLand = false;
            const rules::TypeGrant grant = serverrules::typeGrantOf(*ts.face, ability, &removesLand);
            rules::CardFacts matchFactsMutable = makeFactsForSource(ts.player, ts.card, ts.isSelf);
            matchFactsMutable.typesMutable = true;
            if (!grant.supported()) {
                QStringList why;
                const QString sel = rules::continuousAffectedSelector(ability, why);
                if (why.isEmpty() && !sel.isEmpty()) {
                    const rules::ValidSelector parsed = rules::ValidSelector::parse(sel);
                    if (parsed.isSupported() && matchQuietly(parsed, matchFactsMutable) == rules::Match::No) {
                        continue;
                    }
                }
                result.typesUncertain = true;
                if (ability.has(QStringLiteral("RemoveLandTypes"))) {
                    result.intrinsicLossUncertain = true;
                }
                if (result.uncertaintyReason.isEmpty()) {
                    result.uncertaintyReason =
                        QStringLiteral("type-changing static on %1 is uncertain").arg(ts.face->name);
                }
                continue;
            }
            if (grant.station > 0) {
                const int charge =
                    ts.isSelf
                        ? (preMoveItem
                               ? result.facts.counters.value(QStringLiteral("CHARGE"))
                               : (selfCard ? selfCard->getCounter(selfCard->counterIdForType(QStringLiteral("CHARGE")))
                                           : 0))
                        : (ts.card ? ts.card->getCounter(ts.card->counterIdForType(QStringLiteral("CHARGE"))) : 0);
                if (charge < grant.station) {
                    continue;
                }
            }
            if (matchQuietly(grant.affected, matchFactsMutable) == rules::Match::No) {
                continue;
            }
            rules::CardFacts matchFacts = matchFactsMutable;
            matchFacts.typesMutable = result.typesUncertain;
            const rules::Match m = grant.affected.matches(matchFacts);
            if (m == rules::Match::Unknown) {
                result.typesUncertain = true;
                if (removesLand) {
                    result.intrinsicLossUncertain = true;
                }
                if (result.uncertaintyReason.isEmpty()) {
                    result.uncertaintyReason =
                        QStringLiteral("type-changing static on %1 is uncertain").arg(ts.face->name);
                }
                continue;
            }
            if (m == rules::Match::No) {
                skippedLines.append({grant.affected, matchFactsMutable, removesLand});
                continue;
            }
            if (grant.condition.conditional) {
                const rules::BoardView board =
                    buildLookaheadBoard(game, library, players, ts.player, ts.card, ts.isSelf, controller, selfCard,
                                        result.facts, boardExcluded, result.typesUncertain || existingUncertain());
                const rules::Match gate = grant.condition.evaluate(grant.condition.measure(board, ts.face->svars));
                if (gate == rules::Match::No) {
                    continue;
                }
                if (gate == rules::Match::Unknown) {
                    result.typesUncertain = true;
                    if (removesLand) {
                        result.intrinsicLossUncertain = true;
                    }
                    if (result.uncertaintyReason.isEmpty()) {
                        result.uncertaintyReason =
                            QStringLiteral("type-changing static on %1 is uncertain").arg(ts.face->name);
                    }
                    continue;
                }
            }
            QStringList types = grant.types;
            static const QStringList cardTypes = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                                  "Kindred",  "Land",   "Planeswalker", "Sorcery",     "Tribal"};
            QString chosenType;
            if (ts.isSelf && plan && !plan->chosenValues.isEmpty()) {
                for (const auto &[isColor, val] : plan->chosenValues) {
                    if (!isColor) {
                        chosenType = val;
                    }
                }
            } else if (ts.card) {
                chosenType = ts.card->getChosenType();
            }
            if (grant.chosenType && !chosenType.isEmpty() && !cardTypes.contains(chosenType)) {
                types.append(chosenType);
            } else if (grant.chosenType && grant.removal.any()) {
                continue;
            }
            grantSteps.append({types, removesLand, grant.removal, grant.allCreatureTypes});
            // "As this land enters, choose a basic land type ... this land is the chosen type" (Multiversal Passage):
            // the land is the chosen type because of the choice its as-enters replacement makes, so any self-affecting
            // chosen-type grant (AffectedDefined$ Self) is kept out of the later steps that gate the replacement
            // itself, so it does not take the replacement away (its mana abilities are read by the mana code, CR
            // 305.7). A grant on another card (an Aura's AffectedDefined$ Enchanted) is not the card's own and is kept.
            const bool grantsItself =
                ability.param(QStringLiteral("AffectedDefined")).trimmed() == QLatin1String("Self");
            if (!(ts.isSelf && grant.chosenType && grantsItself)) {
                otherSteps.append(grantSteps.last());
            }
            result.facts.types = baseTypes;
            bool loses = false;
            serverrules::applyTypeGrants(result.facts.types, grantSteps, &loses);
            result.facts.changeling = serverrules::changelingAfter(result.facts.types, baseChangeling, grantSteps);
            QStringList othersOnly = baseTypes;
            bool othersLose = false;
            serverrules::applyTypeGrants(othersOnly, otherSteps, &othersLose);
            result.losesIntrinsic = othersLose;
            if (recheckSkippedTypeLines(skippedLines, result.facts.types, result.facts.changeling,
                                        result.typesUncertain, result.intrinsicLossUncertain) &&
                result.uncertaintyReason.isEmpty()) {
                result.uncertaintyReason = QStringLiteral("dependent type-changing static interaction is uncertain");
            }
        }
    }
    if (!preMoveItem && selfCard) {
        const Server_CardZone *zone = selfCard->getZone();
        if (zone && zone->getPlayer() && zone->getName() == ZoneNames::TABLE) {
            const int pid = zone->getPlayer()->getPlayerId();
            if (game->eotApplyTypes(pid, selfCard->getId(), result.facts.types)) {
                result.facts.typesKnown = true;
            }
            const bool creatureNow = result.facts.types.contains(QLatin1String("Creature")) ||
                                     result.facts.types.contains(QLatin1String("Kindred")) ||
                                     result.facts.types.contains(QLatin1String("Tribal"));
            if (creatureNow && game->eotAllCreatureTypesOf(pid, selfCard->getId())) {
                result.facts.changeling = true;
            }
        }
    }
    if (result.typesUncertain) {
        result.facts.typesMutable = true;
    }

    // Layer 5: Characteristic-defining and continuous SetColor$/AddColor$ statics.
    if (face && !faceDown) {
        bool hasCda = false;
        bool cdaConflict = false;
        QStringList firstCda;
        for (const rules::ScriptAbility &ability : face->statics) {
            if (ability.api != QLatin1String("Continuous") || !ability.has(QStringLiteral("SetColor"))) {
                continue;
            }
            const rules::ColorStatic color = rules::cachedColorStatic(*face, ability);
            if (!color.supported() || !color.defining) {
                continue;
            }
            if (color.condition.conditional) {
                const rules::BoardView board =
                    buildLookaheadBoard(game, library, players, controller, selfCard, true, controller, selfCard,
                                        result.facts, boardExcluded, result.typesUncertain || existingUncertain());
                const rules::Match gate = color.condition.evaluate(color.condition.measure(board, face->svars));
                if (gate == rules::Match::No) {
                    continue;
                }
                if (gate == rules::Match::Unknown) {
                    cdaConflict = true;
                    continue;
                }
            }
            QStringList cdaColors;
            if (resolveLookaheadColors(color.all, color.chosen, color.colors, selfCard, plan, true, cdaColors)) {
                if (!hasCda) {
                    hasCda = true;
                    firstCda = std::move(cdaColors);
                } else if (serverrules::canonicalColors(firstCda) != serverrules::canonicalColors(cdaColors)) {
                    cdaConflict = true;
                }
            }
        }
        if (cdaConflict) {
            result.facts.colorsKnown = false;
            result.colorsUncertain = true;
        } else if (hasCda) {
            result.facts.colors = std::move(firstCda);
            result.facts.colorsKnown = true;
        }
    }

    struct Layer5Effect
    {
        quint64 timestamp = 0;
        bool overwrite = true;
        QStringList colors;
    };
    QList<Layer5Effect> colorEffects;
    bool colorUnknown = false;
    bool colorUnknownMissingStamp = false;
    quint64 maxUnknownColorTs = 0;
    auto noteColorUnknown = [&](quint64 ts) {
        colorUnknown = true;
        if (ts == 0) {
            colorUnknownMissingStamp = true;
        } else if (ts > maxUnknownColorTs) {
            maxUnknownColorTs = ts;
        }
    };
    auto evalColorLine = [&](const Server_Player *owner, const Server_Card *sourceCard, const rules::CardFace *sFace,
                             const rules::ScriptAbility &ability, const serverrules::EffectStaticSource *effect,
                             quint64 timestamp, bool sourceIsSelf) {
        if (ability.api != QLatin1String("Continuous") || !hasBattlefieldEffectZone(ability)) {
            return;
        }
        bool isSet = false;
        rules::ColorStatic setColor;
        QStringList addColors;
        bool addAll = false;
        bool addChosen = false;
        rules::ValidSelector addAffected;
        rules::StaticCondition addCond;
        if (ability.has(QStringLiteral("SetColor"))) {
            setColor = rules::cachedColorStatic(*sFace, ability);
            if (!setColor.supported() || setColor.defining) {
                return;
            }
            isSet = true;
        } else if (ability.has(QStringLiteral("AddColor"))) {
            const QString text = ability.param(QStringLiteral("AddColor")).trimmed();
            static const QSet<QString> knownColors = {QStringLiteral("White"), QStringLiteral("Blue"),
                                                      QStringLiteral("Black"), QStringLiteral("Red"),
                                                      QStringLiteral("Green")};
            if (text == QLatin1String("All")) {
                addAll = true;
            } else if (text == QLatin1String("ChosenColor")) {
                addChosen = true;
            } else {
                for (const QString &part : text.split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
                    const QString cName = part.trimmed();
                    if (!knownColors.contains(cName)) {
                        noteColorUnknown(timestamp);
                        return;
                    }
                    if (!addColors.contains(cName)) {
                        addColors.append(cName);
                    }
                }
                if (addColors.isEmpty()) {
                    return;
                }
            }
            QStringList why;
            const QString sel = rules::continuousAffectedSelector(ability, why);
            addAffected = rules::ValidSelector::parse(sel);
            if (!why.isEmpty() || !addAffected.isSupported() || !rules::AffectedZones::parse(ability).isSupported()) {
                noteColorUnknown(timestamp);
                return;
            }
            addCond = rules::StaticCondition::parse(ability);
            if (addCond.conditional && (!addCond.isSupported() || !addCond.unmeasurable(sFace->svars).isEmpty())) {
                noteColorUnknown(timestamp);
                return;
            }
        } else {
            return;
        }
        rules::CardFacts matchFacts = makeFactsForSource(owner, sourceCard, sourceIsSelf);
        if (effect) {
            serverrules::markRemembered(matchFacts, *effect, selfCard);
        }
        const rules::ValidSelector &affected = isSet ? setColor.affected : addAffected;
        const rules::Match match = affected.matches(matchFacts);
        if (match == rules::Match::No) {
            return;
        }
        if (match != rules::Match::Yes) {
            noteColorUnknown(timestamp);
            return;
        }
        const rules::StaticCondition &cond = isSet ? setColor.condition : addCond;
        if (cond.conditional) {
            const rules::BoardView board =
                buildLookaheadBoard(game, library, players, owner, sourceCard, sourceIsSelf, controller, selfCard,
                                    result.facts, boardExcluded, result.typesUncertain || existingUncertain());
            const rules::Match gate = cond.evaluate(cond.measure(board, sFace->svars));
            if (gate == rules::Match::No) {
                return;
            }
            if (gate != rules::Match::Yes) {
                noteColorUnknown(timestamp);
                return;
            }
        }
        QStringList resolved;
        const bool ok =
            isSet ? resolveLookaheadColors(setColor.all, setColor.chosen, setColor.colors, sourceCard, plan,
                                           sourceIsSelf, resolved)
                  : resolveLookaheadColors(addAll, addChosen, addColors, sourceCard, plan, sourceIsSelf, resolved);
        if (ok) {
            colorEffects.append({timestamp, isSet, std::move(resolved)});
        }
    };

    if (evalCache) {
        for (const serverrules::BoardEvalCache::StaticCardRef &ref : evalCache->colorStaticCards) {
            if (boardExcluded.contains(ref.card) || !ref.printedFace) {
                continue;
            }
            for (const rules::ScriptAbility &ability : ref.printedFace->statics) {
                evalColorLine(ref.player, ref.card, ref.printedFace, ability, nullptr, ref.card->getTimestamp(), false);
            }
        }
    } else {
        for (const Server_Player *p : players) {
            for (const Server_Card *src : serverrules::permanentsOf(p)) {
                if (boardExcluded.contains(src) || src->getFaceDown()) {
                    continue;
                }
                if (const rules::CardFace *sFace = serverrules::printedFaceOf(library, src)) {
                    for (const rules::ScriptAbility &ability : sFace->statics) {
                        evalColorLine(p, src, sFace, ability, nullptr, src->getTimestamp(), false);
                    }
                }
            }
        }
    }
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, library)) {
        evalColorLine(effect.controller, effect.card, effect.face, effect.ability, &effect, effect.timestamp, false);
    }
    if (face && !faceDown) {
        const quint64 selfStamp = std::numeric_limits<quint64>::max();
        for (const rules::ScriptAbility &ability : face->statics) {
            evalColorLine(controller, selfCard, face, ability, nullptr, selfStamp, true);
        }
    }
    if (!preMoveItem && selfCard && selfCard->getZone() && selfCard->getZone()->getPlayer()) {
        const int pid = selfCard->getZone()->getPlayer()->getPlayerId();
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.changesColors && buff.targetPlayerId == pid && buff.targetCardId == selfCard->getId()) {
                colorEffects.append({buff.timestamp, buff.overwriteColors, buff.colors});
            }
        }
    }
    if (!colorEffects.isEmpty()) {
        bool anyOverwrite = false;
        bool anyMissingStamp = false;
        bool allOverwritesEqual = true;
        QStringList firstCanon;
        bool sawOverwrite = false;
        for (const Layer5Effect &e : colorEffects) {
            if (e.timestamp == 0) {
                anyMissingStamp = true;
            }
            if (e.overwrite) {
                anyOverwrite = true;
                const QStringList canon = serverrules::canonicalColors(e.colors);
                if (!sawOverwrite) {
                    sawOverwrite = true;
                    firstCanon = canon;
                } else if (canon != firstCanon) {
                    allOverwritesEqual = false;
                }
            }
        }
        if (!anyOverwrite) {
            for (const Layer5Effect &e : colorEffects) {
                for (const QString &c : e.colors) {
                    if (!result.facts.colors.contains(c)) {
                        result.facts.colors.append(c);
                    }
                }
            }
            if (colorUnknown) {
                result.facts.colorsKnown = false;
                result.colorsUncertain = true;
            }
        } else if (anyMissingStamp) {
            if (colorEffects.size() == 1 && !colorUnknown) {
                result.facts.colors = colorEffects.first().colors;
                result.facts.colorsKnown = true;
            } else if (colorEffects.size() > 1 && allOverwritesEqual && !colorUnknown) {
                bool allAddsInSet = true;
                for (const Layer5Effect &e : colorEffects) {
                    if (!e.overwrite) {
                        for (const QString &c : e.colors) {
                            if (!firstCanon.contains(c)) {
                                allAddsInSet = false;
                                break;
                            }
                        }
                    }
                }
                if (allAddsInSet) {
                    for (const Layer5Effect &e : colorEffects) {
                        if (e.overwrite) {
                            result.facts.colors = e.colors;
                            break;
                        }
                    }
                    result.facts.colorsKnown = true;
                } else {
                    result.facts.colorsKnown = false;
                    result.colorsUncertain = true;
                }
            } else {
                result.facts.colorsKnown = false;
                result.colorsUncertain = true;
            }
        } else {
            std::stable_sort(colorEffects.begin(), colorEffects.end(),
                             [](const Layer5Effect &a, const Layer5Effect &b) { return a.timestamp < b.timestamp; });
            QStringList curColors = result.facts.colors;
            bool curKnown = result.facts.colorsKnown;
            quint64 lastOverwriteTs = 0;
            for (qsizetype i = 0; i < colorEffects.size();) {
                const quint64 ts = colorEffects[i].timestamp;
                qsizetype j = i + 1;
                while (j < colorEffects.size() && colorEffects[j].timestamp == ts) {
                    ++j;
                }
                bool hasGroupOverwrite = false;
                bool overwritesMatch = true;
                QStringList groupCanon;
                const QStringList *groupOverwriteColors = nullptr;
                for (qsizetype k = i; k < j; ++k) {
                    if (!colorEffects[k].overwrite) {
                        continue;
                    }
                    const QStringList canon = serverrules::canonicalColors(colorEffects[k].colors);
                    if (!hasGroupOverwrite) {
                        hasGroupOverwrite = true;
                        groupCanon = canon;
                        groupOverwriteColors = &colorEffects[k].colors;
                    } else if (canon != groupCanon) {
                        overwritesMatch = false;
                    }
                }
                if (!hasGroupOverwrite) {
                    for (qsizetype k = i; k < j; ++k) {
                        for (const QString &c : colorEffects[k].colors) {
                            if (!curColors.contains(c)) {
                                curColors.append(c);
                            }
                        }
                    }
                } else if (!overwritesMatch) {
                    curKnown = false;
                } else {
                    bool addsSubset = true;
                    for (qsizetype k = i; k < j && addsSubset; ++k) {
                        if (colorEffects[k].overwrite) {
                            continue;
                        }
                        for (const QString &c : colorEffects[k].colors) {
                            if (!groupCanon.contains(c)) {
                                addsSubset = false;
                                break;
                            }
                        }
                    }
                    if (addsSubset) {
                        curColors = *groupOverwriteColors;
                        curKnown = true;
                        lastOverwriteTs = ts;
                    } else {
                        curKnown = false;
                    }
                }
                i = j;
            }
            if (colorUnknown &&
                (colorUnknownMissingStamp || maxUnknownColorTs >= lastOverwriteTs || lastOverwriteTs == 0)) {
                curKnown = false;
            }
            result.facts.colorsKnown = curKnown;
            result.colorsUncertain = !curKnown;
            if (curKnown) {
                result.facts.colors = std::move(curColors);
            }
        }
    } else if (colorUnknown) {
        result.facts.colorsKnown = false;
        result.colorsUncertain = true;
    }

    // Layer 6: RemoveAllAbilities$ True (Humility, Dress Down, EffectStatics, and entering permanent's own statics).
    struct Remover
    {
        const Server_Player *player = nullptr;
        const Server_Card *source = nullptr;
        const rules::CardFace *face = nullptr;
        const rules::ScriptAbility *ability = nullptr;
        const serverrules::EffectStaticSource *effect = nullptr;
        rules::LoseAbilitiesStatic spec;
        bool isSelfEntering = false;
        bool uncertain = false;
    };
    QList<Remover> removers;
    if (evalCache) {
        if (evalCache->anyRemoveAllAbilities) {
            for (const serverrules::BoardEvalCache::StaticCardRef &ref : evalCache->cardsWithStatics) {
                if (!ref.hasRemoveAllAbilities || boardExcluded.contains(ref.card) || !ref.printedFace) {
                    continue;
                }
                for (const rules::ScriptAbility &ability : ref.printedFace->statics) {
                    if (!ability.has(QStringLiteral("RemoveAllAbilities")) || !hasBattlefieldEffectZone(ability)) {
                        continue;
                    }
                    rules::LoseAbilitiesStatic spec = rules::cachedLoseAbilitiesStatic(*ref.printedFace, ability);
                    if (spec.present) {
                        removers.append(
                            {ref.player, ref.card, ref.printedFace, &ability, nullptr, std::move(spec), false, false});
                    }
                }
            }
        }
    } else {
        for (const Server_Player *p : players) {
            for (const Server_Card *src : serverrules::permanentsOf(p)) {
                if (boardExcluded.contains(src) || src->getFaceDown()) {
                    continue;
                }
                const rules::CardFace *sFace = serverrules::printedFaceOf(library, src);
                if (!sFace) {
                    continue;
                }
                for (const rules::ScriptAbility &ability : sFace->statics) {
                    if (!ability.has(QStringLiteral("RemoveAllAbilities")) || !hasBattlefieldEffectZone(ability)) {
                        continue;
                    }
                    rules::LoseAbilitiesStatic spec = rules::cachedLoseAbilitiesStatic(*sFace, ability);
                    if (spec.present) {
                        removers.append({p, src, sFace, &ability, nullptr, std::move(spec), false, false});
                    }
                }
            }
        }
    }
    // Kept until the end of this function: the removers point into it.
    const QList<serverrules::EffectStaticSource> effectSources = serverrules::effectStaticSources(game, library);
    for (const serverrules::EffectStaticSource &effect : effectSources) {
        if (!effect.ability.has(QStringLiteral("RemoveAllAbilities"))) {
            continue;
        }
        rules::LoseAbilitiesStatic spec = rules::LoseAbilitiesStatic::parse(effect.ability, effect.face->svars);
        if (spec.present) {
            removers.append(
                {effect.controller, effect.card, effect.face, &effect.ability, &effect, std::move(spec), false, false});
        }
    }
    if (face && !faceDown) {
        for (const rules::ScriptAbility &ability : face->statics) {
            if (!ability.has(QStringLiteral("RemoveAllAbilities")) || !hasBattlefieldEffectZone(ability)) {
                continue;
            }
            rules::LoseAbilitiesStatic spec = rules::cachedLoseAbilitiesStatic(*face, ability);
            if (spec.present) {
                removers.append({controller, selfCard, face, &ability, nullptr, std::move(spec), true, false});
            }
        }
    }

    if (!removers.isEmpty()) {
        bool anyKeywordReader = false;
        for (const Remover &r : removers) {
            if (!r.spec.affected.keywordsRead().isEmpty() || conditionReadsKeywordsLookahead(r.spec.condition)) {
                anyKeywordReader = true;
                break;
            }
        }
        QStringList enteringAddedKws;
        if (!faceDown) {
            if (plan && !plan->copySourceFace.isEmpty()) {
                if (const rules::CardFace *copySrc = findStoredCopySourceFace(library, *plan)) {
                    enteringAddedKws = rules::EtbCopySpec::parse(*copySrc).clone.addKeywords;
                }
            } else if (selfCard) {
                enteringAddedKws = selfCard->getCopyMods().addKeywords;
            }
        }
        const bool keywordModifiersPresent =
            anyKeywordReader &&
            anyKeywordModifiersLookahead(game, players, library, boardExcluded, faceDown ? nullptr : face,
                                         enteringAddedKws, result.facts.counters);

        auto evalRemoverOnSelf = [&](const Remover &r) -> rules::Match {
            rules::CardFacts targetFacts = makeFactsForSource(r.player, r.source, r.isSelfEntering);
            if (r.effect) {
                serverrules::markRemembered(targetFacts, *r.effect, selfCard);
            }
            if (!r.spec.supported()) {
                QStringList why;
                const QString sel = rules::continuousAffectedSelector(*r.ability, why);
                if (!why.isEmpty() || sel.isEmpty()) {
                    return rules::Match::Unknown;
                }
                const rules::ValidSelector parsed = rules::ValidSelector::parse(sel);
                if (!parsed.isSupported()) {
                    return rules::Match::Unknown;
                }
                return parsed.matches(targetFacts) == rules::Match::No ? rules::Match::No : rules::Match::Unknown;
            }
            if (keywordModifiersPresent &&
                (!r.spec.affected.keywordsRead().isEmpty() || conditionReadsKeywordsLookahead(r.spec.condition))) {
                return rules::Match::Unknown;
            }
            rules::Match gate = rules::Match::Yes;
            if (r.spec.condition.conditional) {
                const rules::BoardView board = buildLookaheadBoard(
                    game, library, players, r.player, r.source, r.isSelfEntering, controller, selfCard, result.facts,
                    boardExcluded, result.typesUncertain || existingUncertain());
                gate = r.spec.condition.evaluate(r.spec.condition.measure(board, r.face->svars));
                if (gate == rules::Match::No) {
                    return rules::Match::No;
                }
            }
            const rules::Match match = r.spec.affected.matches(targetFacts);
            if (match == rules::Match::No) {
                return rules::Match::No;
            }
            if (gate == rules::Match::Unknown || match == rules::Match::Unknown) {
                return rules::Match::Unknown;
            }
            return rules::Match::Yes;
        };

        auto evalRemoverOnPermanent = [&](const Remover &r, const Server_Card *target) -> rules::Match {
            const Server_CardZone *tz = target ? target->getZone() : nullptr;
            const Server_AbstractPlayer *tc = tz ? tz->getPlayer() : nullptr;
            if (!tc) {
                return rules::Match::No;
            }
            auto targetFacts = [&] {
                rules::CardFacts f = serverrules::factsOf(library, target, tc == r.player, target == r.source,
                                                          r.source && r.source->getParentCard() == target, r.source);
                if (r.effect) {
                    serverrules::markRemembered(f, *r.effect, target);
                }
                const ExistingTypesResult existing = existingTypesOf(players, library, target, boardExcluded);
                if (existing.typesKnown) {
                    f.typesKnown = true;
                    f.types = existing.types;
                    f.changeling = existing.changeling;
                }
                f.typesMutable = existing.typesUncertain;
                if (face && !faceDown && !f.typesMutable) {
                    // Check if the entering permanent itself has a type-changing static that could change target's
                    // types.
                    rules::CardFacts fMut = f;
                    fMut.typesMutable = true;
                    fMut.youControl = (tc == controller);
                    fMut.isSource = false;
                    fMut.sourceAttachedTo = false;
                    for (const rules::ScriptAbility &ab : face->statics) {
                        if (!rules::changesTypes(ab) || !hasBattlefieldEffectZone(ab)) {
                            continue;
                        }
                        const rules::TypeGrant grant = serverrules::typeGrantOf(*face, ab);
                        if (grant.supported() && matchQuietly(grant.affected, fMut) == rules::Match::No) {
                            continue;
                        }
                        f.typesMutable = true;
                        break;
                    }
                }
                return f;
            };
            if (!r.spec.supported()) {
                QStringList why;
                const QString sel = rules::continuousAffectedSelector(*r.ability, why);
                if (!why.isEmpty() || sel.isEmpty()) {
                    return rules::Match::Unknown;
                }
                const rules::ValidSelector parsed = rules::ValidSelector::parse(sel);
                if (!parsed.isSupported()) {
                    return rules::Match::Unknown;
                }
                return parsed.matches(targetFacts()) == rules::Match::No ? rules::Match::No : rules::Match::Unknown;
            }
            if (keywordModifiersPresent &&
                (!r.spec.affected.keywordsRead().isEmpty() || conditionReadsKeywordsLookahead(r.spec.condition))) {
                return rules::Match::Unknown;
            }
            rules::Match gate = rules::Match::Yes;
            if (r.spec.condition.conditional) {
                const rules::BoardView board = buildLookaheadBoard(
                    game, library, players, r.player, r.source, r.isSelfEntering, controller, selfCard, result.facts,
                    boardExcluded, result.typesUncertain || existingUncertain());
                gate = r.spec.condition.evaluate(r.spec.condition.measure(board, r.face->svars));
                if (gate == rules::Match::No) {
                    return rules::Match::No;
                }
            }
            const rules::Match match = r.spec.affected.matches(targetFacts());
            if (match == rules::Match::No) {
                return rules::Match::No;
            }
            return (gate == rules::Match::Unknown || match == rules::Match::Unknown) ? rules::Match::Unknown
                                                                                     : rules::Match::Yes;
        };

        for (Remover &r : removers) {
            if (r.effect) {
                continue;
            }
            for (const Remover &other : removers) {
                const rules::Match m =
                    r.isSelfEntering ? evalRemoverOnSelf(other) : evalRemoverOnPermanent(other, r.source);
                if (m != rules::Match::No) {
                    r.uncertain = true;
                    break;
                }
            }
        }

        bool anyDefinite = false;
        bool anyUnknown = false;
        for (const Remover &r : removers) {
            const rules::Match m = evalRemoverOnSelf(r);
            if (m == rules::Match::No) {
                continue;
            }
            if (m == rules::Match::Yes && r.spec.supported() && !r.uncertain) {
                anyDefinite = true;
            } else {
                anyUnknown = true;
                if (result.uncertaintyReason.isEmpty()) {
                    result.uncertaintyReason = QStringLiteral("%1 may have lost its abilities").arg(cardLabel);
                }
            }
        }
        if (anyDefinite) {
            result.abilityLoss = AbilityLossKind::Lost;
        } else if (anyUnknown) {
            result.abilityLoss = AbilityLossKind::Unknown;
        }
    }

    return result;
}

/// The enters-tapped condition a self replacement carries: its own EnterTapped, or the conditional tap follow-up of
/// an enters-with-counters body. @p scratch holds the latter.
const rules::ReplacementSpec::EnterTapped *selfTapCondition(const rules::ReplacementSpec &spec,
                                                            rules::ReplacementSpec::EnterTapped &scratch)
{
    if (spec.kind == rules::ReplacementSpec::SelfEntersTapped) {
        return &spec.enterTapped;
    }
    // "As it enters, choose a type. Then you may pay N life; if you don't, it enters tapped" (Multiversal Passage).
    if (spec.kind == rules::ReplacementSpec::EnterPromptLine && spec.enterPrompt.tapUnlessPayLife > 0 &&
        spec.enterPrompt.reasons.isEmpty()) {
        scratch.mode = rules::ReplacementSpec::EnterTapped::UnlessPayLife;
        scratch.payLife = spec.enterPrompt.tapUnlessPayLife;
        return &scratch;
    }
    if (spec.kind == rules::ReplacementSpec::SelfEntersWithCounters && spec.rememberedCounters.tapAfter) {
        scratch.mode = spec.rememberedCounters.tapCheckSvar.isEmpty()
                           ? rules::ReplacementSpec::EnterTapped::Unconditional
                           : rules::ReplacementSpec::EnterTapped::ConditionSVar;
        scratch.checkSvar = spec.rememberedCounters.tapCheckSvar;
        scratch.compare = spec.rememberedCounters.tapCompare;
        return &scratch;
    }
    return nullptr;
}

bool hasSelfEntersTapped(const rules::CardFace &face, const EnterPlan &plan, const QString &prof)
{
    const QString selfTapKey = QStringLiteral("selfEntersTapped:%1").arg(prof);
    const QString selfUnlessLifeKey = QStringLiteral("selfUnlessLife:%1").arg(prof);
    const QString selfUnlessRevealKey = QStringLiteral("selfUnlessReveal:%1").arg(prof);
    for (const rules::ScriptAbility &r : face.replacements) {
        const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(face, r);
        rules::ReplacementSpec::EnterTapped scratch;
        const rules::ReplacementSpec::EnterTapped *et = selfTapCondition(spec, scratch);
        if (!et) {
            continue;
        }
        if (et->mode == rules::ReplacementSpec::EnterTapped::UnlessPayLife) {
            if (!plan.usedLines.contains(selfUnlessLifeKey)) {
                return true;
            }
        } else if (et->mode == rules::ReplacementSpec::EnterTapped::UnlessReveal ||
                   et->mode == rules::ReplacementSpec::EnterTapped::UnlessRevealOrControl) {
            if (!plan.usedLines.contains(selfUnlessRevealKey)) {
                return true;
            }
        } else if (!plan.usedLines.contains(selfTapKey)) {
            return true;
        }
    }
    return false;
}

bool hasSelfDoesntUntap(const rules::CardFace &face)
{
    for (const rules::ScriptAbility &r : face.replacements) {
        if (rules::cachedReplacementSpec(face, r).kind == rules::ReplacementSpec::SelfDoesntUntap) {
            return true;
        }
    }
    return false;
}

bool hasSelfEtbCountersOrPrepared(const rules::CardFace &face, bool hasPrepareSpell)
{
    for (const QString &kw : face.keywords) {
        if (rules::EtbCounter::parse(kw, face.svars).isValid()) {
            return true;
        }
        if (hasPrepareSpell && rules::EtbPrepared::parse(kw, face.svars).isValid()) {
            return true;
        }
    }
    return false;
}

bool hasSelfVividCounters(const rules::CardFace &face)
{
    for (const rules::ScriptAbility &r : face.replacements) {
        const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(face, r);
        if (spec.kind == rules::ReplacementSpec::SelfEntersTapped &&
            spec.enterTapped.mode == rules::ReplacementSpec::EnterTapped::Unconditional &&
            spec.enterTapped.counterCount > 0) {
            return true;
        }
    }
    return false;
}

rules::CardFace strippedFaceCopy(const rules::CardFace &face)
{
    rules::CardFace stripped = face;
    stripped.keywords.clear();
    stripped.abilities.clear();
    stripped.triggers.clear();
    stripped.statics.clear();
    stripped.replacements.clear();
    stripped.specCache.parsed.reset();
    return stripped;
}

/// The plan's key for "this profile's enters-under-chosen-control line (index @p rIdx) was settled"; the pre-move plan
/// and the after-the-move report must agree on it.
QString enterControlKey(const QString &profile, int rIdx)
{
    return QStringLiteral("enterControl:%1:%2").arg(profile).arg(rIdx);
}

QList<Server_Card *> preMoveCopyCandidates(Server_Game *game,
                                           const rules::CardScriptLibrary &library,
                                           const rules::EtbCopySpec &spec,
                                           Server_Player *controller,
                                           const Server_Card *entering,
                                           const QSet<const Server_Card *> &excludedFromBoard,
                                           bool &blocked)
{
    QList<Server_Card *> candidates;
    blocked = false;
    const bool grave = spec.clone.choiceZone == QLatin1String("Graveyard");
    for (Server_Player *player : serverrules::livePlayers(game)) {
        const Server_CardZone *zone = player->getZones().value(grave ? ZoneNames::GRAVE : ZoneNames::TABLE);
        for (Server_Card *card : zone ? zone->getCards() : QList<Server_Card *>()) {
            if (grave ? (card == entering) : (excludedFromBoard.contains(card) || !serverrules::exists(card))) {
                continue;
            }
            rules::CardFacts facts = serverrules::factsOf(library, card, player == controller, false);
            if (grave) {
                facts.ownerKnown = true;
                facts.youOwn = player == controller;
                facts.offBattlefield = true;
            }
            if (spec.clone.choicesSelector.matches(facts) != rules::Match::Yes) {
                continue;
            }
            if (EnterBatch::entersUnderChosenControl(library, card)) {
                blocked = true;
                continue;
            }
            const rules::CardFace *graveFace = grave ? serverrules::faceOf(library, card) : nullptr;
            const bool copyable = grave ? (!card->getFaceDown() && card->getCopyOf().isEmpty() && graveFace &&
                                           graveFace->copyFaceFrom.isEmpty() && card->getTokenScript().isEmpty())
                                        : effecthandlers::copyBlockReason(library, card).isEmpty();
            if (copyable) {
                candidates.append(card);
            } else {
                blocked = true;
            }
        }
    }
    return candidates;
}

QList<Server_Card *> preMoveDevourCandidates(const rules::CardScriptLibrary &library,
                                             const rules::EtbDevour &devour,
                                             Server_Player *controller,
                                             const QSet<const Server_Card *> &excludedFromBoard)
{
    QList<Server_Card *> candidates;
    const rules::ValidSelector selector = rules::ValidSelector::parse(devour.selector);
    const Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
    for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
        if (excludedFromBoard.contains(card) || card->isOfferedTrigger() || !serverrules::exists(card)) {
            continue;
        }
        if (!effectsupport::moveProhibitedRefusal(card, /*sacrifice=*/true, QStringLiteral("Graveyard"), controller,
                                                  controller && controller->getGame() &&
                                                      controller->getGame()->isResolvingTriggered())
                 .isEmpty()) {
            continue;
        }
        const rules::CardFacts facts = serverrules::factsOf(library, card, true, false);
        const rules::Match m = selector.matches(facts);
        if (m == rules::Match::Yes || (m == rules::Match::Unknown && facts.typesKnown)) {
            candidates.append(card);
        }
    }
    return candidates;
}

bool evaluatePreMoveTapAndUntap(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const PreMoveEnterItem &item,
                                const rules::CardFace &face,
                                const EnterBatch::AskFn &ask,
                                const QSet<const Server_Card *> &excludedFromBoard,
                                QHash<int, int> &lifeSpentByPlayer,
                                EnterPlan &plan,
                                QString *errorOut)
{
    Server_Player *controller = item.controller;
    const QString prof = EnterBatch::profileKey(face, plan);
    const bool etbVetoed = rules::checkSupport(face).etbVetoed;
    const EnterLookahead lookahead =
        evaluateEnterLookahead(game, library, controller, item.card, &face, &item, &plan, excludedFromBoard);
    const bool ownAbilitiesLost = lookahead.losesOwnEtbAbilities();
    const bool ownAbilitiesUncertain = lookahead.abilityLossUncertain();

    const QString noUntapKey = QStringLiteral("selfDoesntUntap:%1").arg(prof);
    if (!etbVetoed && !plan.usedLines.contains(noUntapKey) && hasSelfDoesntUntap(face)) {
        if (ownAbilitiesLost) {
            plan.usedLines.insert(noUntapKey);
        } else if (ownAbilitiesUncertain) {
            plan.usedLines.insert(noUntapKey);
            plan.manualFallback = true;
            plan.deferredNotices.append(
                {lookahead.uncertaintyReason, QStringLiteral("doesn't untap"), QStringLiteral("enter-copy")});
        } else {
            plan.doesntUntap = true;
            plan.usedLines.insert(noUntapKey);
        }
    }

    if (plan.tapDecided) {
        return true;
    }

    const QList<Server_Player *> live = serverrules::livePlayers(game);
    const std::shared_ptr<const rules::TurnHistory> enterHistory = serverrules::turnHistoryFor(game);
    const auto factsFn = [&](const Server_Player *holderPlayer, const Server_Card *holder) {
        return holderFactsForLookahead(lookahead, library, controller, holderPlayer, item.card, holder);
    };
    bool extTappedUnknown = false;
    QList<int> selfExileIds;
    const bool extTapped = entersTappedByLine(game, library, live, item.card, controller, excludedFromBoard,
                                              &extTappedUnknown, factsFn, &selfExileIds);
    bool extUntappedUnreadable = false;
    const bool extUntapped = entersUntappedByLine(game, library, live, item.card, controller, excludedFromBoard,
                                                  extUntappedUnreadable, factsFn);
    const auto settleSelfExile = [&]() {
        if (extTapped && !extUntapped && plan.finalTapped) {
            plan.retireEffectIds.append(selfExileIds);
        }
    };

    const QString selfTapKey = QStringLiteral("selfEntersTapped:%1").arg(prof);
    const QString selfUnlessLifeKey = QStringLiteral("selfUnlessLife:%1").arg(prof);
    const QString selfUnlessRevealKey = QStringLiteral("selfUnlessReveal:%1").arg(prof);

    bool selfTapped = false;
    int tapUnlessLife = 0;
    std::optional<rules::ReplacementSpec::EnterTapped> tapUnlessReveal; // a copy: the parsed line ends with its pass
    bool selfTapUncertain = false;
    if (!etbVetoed && !ownAbilitiesLost) {
        if (ownAbilitiesUncertain) {
            selfTapUncertain = hasSelfEntersTapped(face, plan, prof);
        } else {
            for (const rules::ScriptAbility &r : face.replacements) {
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(face, r);
                rules::ReplacementSpec::EnterTapped scratch;
                const rules::ReplacementSpec::EnterTapped *et = selfTapCondition(spec, scratch);
                if (!et) {
                    continue;
                }
                const EnterLineGate gate = selfEnterLineGate(spec, qobject_cast<const Server_Card *>(plan.card.data()),
                                                             lookahead.facts, enterHistory.get());
                if (gate == EnterLineGate::No) {
                    continue;
                }
                if (gate == EnterLineGate::Unknown) {
                    selfTapUncertain = true;
                    continue;
                }
                if (et->mode == rules::ReplacementSpec::EnterTapped::UnlessPayLife) {
                    if (!plan.usedLines.contains(selfUnlessLifeKey) && et->payLife > tapUnlessLife) {
                        tapUnlessLife = et->payLife;
                    }
                } else if (et->mode == rules::ReplacementSpec::EnterTapped::UnlessReveal ||
                           et->mode == rules::ReplacementSpec::EnterTapped::UnlessRevealOrControl) {
                    if (!plan.usedLines.contains(selfUnlessRevealKey) && !tapUnlessReveal) {
                        tapUnlessReveal = *et;
                    }
                } else {
                    bool unknown = false;
                    if (!plan.usedLines.contains(selfTapKey) &&
                        selfEnterConditionHolds(*et, face, library, live, game, controller, item.card,
                                                excludedFromBoard, game->getActivePlayer(), lifeSpentByPlayer,
                                                &unknown)) {
                        selfTapped = true;
                    } else if (unknown) {
                        selfTapUncertain = true;
                        break;
                    }
                }
            }
        }
    }

    if (!extUntapped && extUntappedUnreadable) {
        if (plan.effectTapped || extTapped || selfTapped || tapUnlessLife > 0 || tapUnlessReveal.has_value()) {
            TapOrderLine unknownLine{1, TapOrderLine::Kind::ExtUntappedUnreadable, QStringLiteral("extUntapUnknown"), 0,
                                     false};
            const auto unknownRes = runTapOrder({plan.effectTapped, 0, false}, {unknownLine});
            if (unknownRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unknown) {
                plan.deferUntappedGap = true;
            }
        }
        plan.finalTapped = plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessLifeKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        return true;
    }

    if (extTappedUnknown || (!extUntapped && !extTapped && selfTapUncertain)) {
        const QString reason = !lookahead.uncertaintyReason.isEmpty()
                                   ? lookahead.uncertaintyReason
                                   : QStringLiteral("static interaction on enters-tapped replacement is uncertain");
        plan.deferredNotices.append({reason, QStringLiteral("enters tapped"), QStringLiteral("enter")});
        plan.finalTapped = plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessLifeKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.manualFallback = true;
        plan.tapDecided = true;
        return true;
    }

    QList<TapOrderLine> baseLines;
    if (selfTapped) {
        baseLines.append({0, TapOrderLine::Kind::SelfTapped, QStringLiteral("selfTap"), 0, false});
    }
    if (extTapped) {
        baseLines.append({1, TapOrderLine::Kind::ExtTapped, QStringLiteral("extTap"), 0, false});
    }
    if (extUntapped) {
        baseLines.append({1, TapOrderLine::Kind::ExtUntapped, QStringLiteral("extUntap"), 0, false});
    }
    const TapOrderState start{plan.effectTapped, 0, false};
    const int playerId = controller->getPlayerId();
    const QString cardLabel = plan.displayName.isEmpty() ? face.name : plan.displayName;

    if (tapUnlessLife > 0) {
        QList<TapOrderLine> declineLines = baseLines;
        declineLines.append({0, TapOrderLine::Kind::SelfUnlessLife, selfUnlessLifeKey, tapUnlessLife, false});
        const auto declineRes = runTapOrder(start, declineLines);
        const int availableLife =
            serverrules::payableLife(controller, rules::LifePayment::NotACost) - lifeSpentByPlayer.value(playerId);
        const bool canPay = controller->hasLifeCounter() && availableLife >= tapUnlessLife;
        QList<TapOrderLine> payLines = baseLines;
        payLines.append({0, TapOrderLine::Kind::SelfUnlessLife, selfUnlessLifeKey, tapUnlessLife, true});
        const auto payRes = runTapOrder(start, payLines);
        if (declineRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
            payRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
            !betterTapState(declineRes.state, payRes.state)) {
            PromptSpec pspec =
                twoOptionPrompt(PromptSpec::UnlessPay, playerId,
                                QStringLiteral("Pay %1 life so %2 enters untapped?").arg(tapUnlessLife).arg(cardLabel),
                                QStringLiteral("pay"), QStringLiteral("decline"),
                                QStringLiteral("Pay %1 life").arg(tapUnlessLife), QStringLiteral("Enter tapped"));
            pspec.min = 1;
            pspec.max = 1;
            pspec.noPromptIfUnanswered = !canPay;
            QStringList keys;
            if (!ask(pspec, keys)) {
                return false;
            }
            if (!keys.isEmpty()) {
                const bool wantsPay = keys.first() == QLatin1String("pay");
                if (wantsPay && !canPay) {
                    if (errorOut) {
                        *errorOut = QStringLiteral("no longer enough life to pay");
                    }
                    return false;
                }
                if (wantsPay) {
                    plan.payLifeTotal += tapUnlessLife;
                    lifeSpentByPlayer[playerId] += tapUnlessLife;
                    plan.finalTapped = payRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                                           ? payRes.state.tapped
                                           : false;
                } else {
                    plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                                           ? declineRes.state.tapped
                                           : true;
                }
                plan.usedLines.insert(selfTapKey);
                plan.usedLines.insert(selfUnlessLifeKey);
                plan.usedLines.insert(selfUnlessRevealKey);
                plan.tapDecided = true;
                settleSelfExile();
                return true;
            }
        }
        plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                               ? declineRes.state.tapped
                               : plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessLifeKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        settleSelfExile();
        return true;
    }

    if (tapUnlessReveal) {
        QList<TapOrderLine> declineLines = baseLines;
        declineLines.append({0, TapOrderLine::Kind::SelfUnlessReveal, selfUnlessRevealKey, 0, false});
        const auto declineRes = runTapOrder(start, declineLines);
        // A matching permanent already controlled makes the choice free: no prompt.
        if (tapUnlessReveal->mode == rules::ReplacementSpec::EnterTapped::UnlessRevealOrControl &&
            controlsMatching(library, controller, tapUnlessReveal->selector)) {
            QList<TapOrderLine> freeLines = baseLines;
            freeLines.append({0, TapOrderLine::Kind::SelfUnlessReveal, selfUnlessRevealKey, 0, true});
            const auto freeRes = runTapOrder(start, freeLines);
            plan.finalTapped =
                freeRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique ? freeRes.state.tapped : false;
            plan.usedLines.insert(selfTapKey);
            plan.usedLines.insert(selfUnlessRevealKey);
            plan.tapDecided = true;
            settleSelfExile();
            return true;
        }
        const QList<std::pair<QString, QString>> choices =
            revealCandidates(library, controller, tapUnlessReveal->selector);
        if (!choices.isEmpty()) {
            QList<TapOrderLine> revealLines = baseLines;
            revealLines.append({0, TapOrderLine::Kind::SelfUnlessReveal, selfUnlessRevealKey, 0, true});
            const auto revealRes = runTapOrder(start, revealLines);
            if (declineRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                revealRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                !betterTapState(declineRes.state, revealRes.state)) {
                PromptSpec pspec;
                pspec.kind = PromptSpec::UnlessPay;
                pspec.responderId = playerId;
                pspec.min = 1;
                pspec.max = 1;
                pspec.text = QStringLiteral("Reveal a card from your hand so %1 enters untapped?").arg(cardLabel);
                // The number of matching cards in hand is hidden information; do not leak it through total (#3165).
                pspec.hidesAmounts = true;
                for (const auto &choice : choices) {
                    pspec.options.append({choice.first, choice.second});
                }
                pspec.options.append({QStringLiteral("decline"), QStringLiteral("Enter tapped")});
                QStringList keys;
                if (!ask(pspec, keys)) {
                    return false;
                }
                Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
                Server_Card *shown = nullptr;
                const bool wantsReveal = !keys.isEmpty() && keys.first().startsWith(QLatin1String("reveal:"));
                if (wantsReveal && hand) {
                    bool ok = false;
                    const int handId = keys.first().mid(7).toInt(&ok);
                    shown = ok ? hand->getCard(handId) : nullptr;
                }
                if (wantsReveal && !shown) {
                    if (errorOut) {
                        *errorOut = QStringLiteral("the chosen card is no longer in hand");
                    }
                    return false;
                }
                if (shown) {
                    plan.revealCards.append(shown);
                    plan.finalTapped = revealRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                                           ? revealRes.state.tapped
                                           : false;
                } else {
                    plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                                           ? declineRes.state.tapped
                                           : true;
                }
                plan.usedLines.insert(selfTapKey);
                plan.usedLines.insert(selfUnlessRevealKey);
                plan.tapDecided = true;
                settleSelfExile();
                return true;
            }
        }
        plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                               ? declineRes.state.tapped
                               : plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        settleSelfExile();
        return true;
    }

    const auto res = runTapOrder(start, baseLines);
    plan.finalTapped =
        res.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique ? res.state.tapped : plan.effectTapped;
    plan.usedLines.insert(selfTapKey);
    plan.tapDecided = true;
    settleSelfExile();
    return true;
}

} // namespace

EnterPlan EnterPlan::fromEvent(const Server_Game *game, const TriggerEvent &event)
{
    EnterPlan plan;
    plan.card = event.subject;
    plan.zoneChanges = event.subjectZoneChanges;
    plan.token = event.token;
    if (const auto *card = qobject_cast<const Server_Card *>(event.subject.data())) {
        plan.manualTapped = !event.token && game->wasManuallyTappedOnMove(card, event.subjectZoneChanges);
        plan.effectTapped = !plan.manualTapped && card->getTapped();
        plan.backFaceUp = !card->getActiveFace().isEmpty();
        const QMap<int, int> counters = card->getCounters();
        for (auto it = counters.cbegin(); it != counters.cend(); ++it) {
            const QString type = card->getCounterType(it.key());
            if (!type.isEmpty() && it.value() > 0) {
                plan.effectCounters[type] += it.value();
            }
        }
    }
    return plan;
}

QString EnterBatch::profileKey(const rules::CardFace &face, const EnterPlan &plan)
{
    return QStringLiteral("%1#%2#%3").arg(face.name).arg(plan.copyCount).arg(plan.backFaceUp ? 1 : 0);
}

/// AURA-HOST: whether a `Mode$ CantAttach` static may stop @p attacher going onto @p host. True when one forbids it or
/// can't be judged (the host is then not offered). Mirrors attach_handler.cpp's cantAttachRefusal, conservatively: a
/// part the server can't read means "maybe", never "no".
bool cantAttachCovers(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      const Server_Card *attacher,
                      const Server_Card *host)
{
    const int attacherController =
        attacher->getZone() && attacher->getZone()->getPlayer() ? attacher->getZone()->getPlayer()->getPlayerId() : -1;
    const int hostController =
        host->getZone() && host->getZone()->getPlayer() ? host->getZone()->getPlayer()->getPlayerId() : -1;
    for (Server_Player *p : serverrules::livePlayers(game)) {
        for (const Server_Card *card : serverrules::permanentsOf(p)) {
            const rules::CardFace *face =
                (card->getFaceDown() || !serverrules::exists(card)) ? nullptr : serverrules::faceOf(library, card);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &line : face->statics) {
                const rules::CantAttachStatic spec = rules::CantAttachStatic::parse(line);
                if (!spec.present) {
                    continue;
                }
                auto judge = [&](bool has, const rules::ValidSelector &selector, const Server_Card *subject,
                                 int subjectController) {
                    if (!has) {
                        return rules::Match::Yes;
                    }
                    if (!selector.unsupported.isEmpty()) {
                        return rules::Match::Unknown;
                    }
                    const rules::CardFacts facts =
                        serverrules::factsOf(library, subject, subjectController == p->getPlayerId(), subject == card,
                                             card->getParentCard() == subject, card);
                    return selector.matches(facts);
                };
                QList<rules::Match> parts = {judge(spec.hasCard, spec.card, attacher, attacherController),
                                             judge(spec.hasTarget, spec.target, host, hostController)};
                if (spec.hasCardToTarget || spec.condition.conditional || !spec.reasons.isEmpty()) {
                    parts.append(rules::Match::Unknown); // a part judged only while casting, or not at all
                }
                if (parts.contains(rules::Match::No)) {
                    continue; // this static doesn't cover this attach
                }
                return true; // it forbids it, or may and the server can't tell
            }
        }
    }
    return false;
}

/// AURA-HOST (CR 303.4f): an Aura entering the battlefield without being cast chooses what it enchants. Returns the
/// question, or nothing when there is nothing to ask (not an Aura, already attached, cast, no legal host).
std::optional<PendingResolve>
auraHostPrompt(Server_Game *game, const rules::CardScriptLibrary &library, Server_Player *controller, Server_Card *card)
{
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face || !face->types.contains(QLatin1String("Aura")) || card->getFaceDown() || card->getParentCard() ||
        card->getEnchantedPlayerId() >= 0 || !card->getEnteredCastFrom().isEmpty() ||
        rules::checkSupport(*face).etbVetoed) {
        return std::nullopt;
    }
    const rules::AttachSpec spec = rules::AttachSpec::parse(*face);
    if (spec.enchants.size() != 1 || !spec.enchants.first().isSupported()) {
        return std::nullopt;
    }
    const rules::AttachSpec::Enchant &enchant = spec.enchants.first();
    PendingResolve pending;
    pending.casterId = controller->getPlayerId();
    pending.responderId = controller->getPlayerId();
    pending.cardId = card->getId();
    pending.cardName = card->getName();
    pending.enterCopy = true; // answered through answerEnterCopy
    pending.enterAttachHost = true;
    pending.spec.min = 1;
    pending.spec.max = 1;
    pending.spec.text = QStringLiteral("Choose what %1 enchants").arg(card->getName());
    if (enchant.playerTarget) {
        pending.spec.kind = PromptSpec::PickPlayer;
        for (Server_Player *p : serverrules::livePlayers(game)) {
            if (!enchant.allowsPlayer(p->getPlayerId(), controller->getPlayerId())) {
                continue;
            }
            pending.spec.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                         QString::fromStdString(p->getUserInfo()->name()), p->getPlayerId()});
        }
    } else {
        pending.spec.kind = PromptSpec::PickCards;
        for (Server_Player *p : serverrules::livePlayers(game)) {
            Server_CardZone *table = p->getZones().value(ZoneNames::TABLE);
            for (Server_Card *host : table ? table->getCards() : QList<Server_Card *>()) {
                if (host == card || host->isOfferedTrigger() || host->getFaceDown() || !serverrules::exists(host)) {
                    continue;
                }
                const rules::CardFacts facts = serverrules::factsOf(library, host, p == controller, false, false, card);
                if (enchant.selector.matches(facts) != rules::Match::Yes) {
                    continue; // no, or a host the server can't judge: never offer it
                }
                if (protectedFrom(library, host, card) != rules::Match::No ||
                    cantAttachCovers(game, library, card, host)) {
                    continue;
                }
                pending.spec.options.append({effectsupport::cardOptionKey(host), effecthandlers::nameOf(host),
                                             p->getPlayerId(), ZoneNames::TABLE, host->getId()});
            }
        }
    }
    if (pending.spec.options.isEmpty() || pending.spec.options.size() > 40) {
        return std::nullopt; // nothing legal (the Aura SBA reports it), or too many to ask safely
    }
    return pending;
}

struct EffectEnterCopyOutcome
{
    enum class Kind
    {
        None,
        Refused,
        Copy
    };
    Kind kind = Kind::None;
    QString key; ///< `effcopy:<effectId>` usedLines key
    int effectId = -1;
    QString copiedName;
    QString reason;
};

/// Resolves one live Effect's enter-as-a-copy line for @p face against @p facts, without changing any card or plan.
static EffectEnterCopyOutcome effectEnterCopyForSource(Server_Game *game,
                                                       const rules::CardScriptLibrary &library,
                                                       const rules::CardFace *face,
                                                       const serverrules::EffectReplacementSource &source,
                                                       const rules::CardFacts &facts)
{
    EffectEnterCopyOutcome out;
    for (const rules::ScriptAbility &line : source.lines) {
        const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*source.face, line);
        if (spec.kind != rules::ReplacementSpec::EffectEnterCopyLine) {
            continue;
        }
        const rules::Match matched = matchQuietly(spec.effectEnterCopy.validCard, facts);
        if (matched == rules::Match::No) {
            continue;
        }
        out.key = QStringLiteral("effcopy:%1").arg(source.effectId);
        out.effectId = source.effectId;
        const auto refuse = [&](const QString &reason) {
            out.kind = EffectEnterCopyOutcome::Kind::Refused;
            out.reason = reason;
            return out;
        };
        if (matched != rules::Match::Yes) {
            return refuse(QStringLiteral("whether it is a creature or planeswalker is not known"));
        }
        if (rules::EtbCopySpec::parse(*face).present) {
            return refuse(QStringLiteral("it has its own enters-as-a-copy line too (order not chosen)"));
        }
        const Server_Card *copied = source.remembered.isEmpty() ? nullptr : source.remembered.first();
        QString copiedName; // the name to copy: the live card's, or its last-known one when it has left
        if (!copied && source.rememberedCount == 1) {
            // The chosen creature left the battlefield: copy its last-known copiable values, which are the ones
            // the turn history noted when it left (a token that ceased to exist has none and stays refused).
            const std::shared_ptr<const rules::TurnHistory> history = game->getTurnHistory();
            for (const EffectStatic &entry : game->getEffectStatics()) {
                if (entry.id != source.effectId || entry.remembered.size() != 1) {
                    continue;
                }
                const RememberedObject &object = entry.remembered.first();
                const Server_Card *left = object.recorded && object.object.isNull()
                                              ? nullptr
                                              : serverrules::findCardByObject(game, object.card);
                // sameObject() can't be used: it needs the card to still be in the recorded zone, and this one
                // has left it. Exactly one zone change since it was chosen means it is that same object,
                // and the move out of the battlefield is the one the history noted.
                if (!left || !history || object.zone != QLatin1String(ZoneNames::TABLE) || object.zoneChanges < 0 ||
                    left->getZoneChanges() - object.zoneChanges != 1) {
                    break;
                }
                for (auto move = history->moves.crbegin(); move != history->moves.crend(); ++move) {
                    if (move->card != reinterpret_cast<quintptr>(left) ||
                        move->from != QLatin1String(ZoneNames::TABLE)) {
                        continue;
                    }
                    if (move->facts.nameKnown && !move->facts.name.isEmpty() &&
                        !(move->facts.tokenKnown && move->facts.isToken)) {
                        copied = left;
                        copiedName = move->facts.name;
                    }
                    break;
                }
                break; // an Effect's id is unique
            }
        }
        if (!copied) {
            return refuse(QStringLiteral("the chosen creature is no longer on the battlefield"));
        }
        if (copiedName.isEmpty()) {
            copiedName = copied->getName();
        }
        QString blocked;
        if (copied->getZone() && copied->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            blocked = effecthandlers::copyBlockReason(library, copied);
        } else {
            // Left the battlefield: judge the same limits on its last-known values (a plain printed card only).
            const rules::CardFace *leftFace = serverrules::printedFaceOf(library, copied);
            if (copied->getFaceDown() || !copied->getTokenScript().isEmpty() || !copied->getCopyOf().isEmpty() ||
                !copied->getActiveFace().isEmpty() || copied->isPrototyped() || !leftFace ||
                !leftFace->copyFaceFrom.isEmpty()) {
                blocked = QStringLiteral("it is a token, a copy or in another face; copy it by hand");
            }
        }
        if (!blocked.isEmpty()) {
            return refuse(QStringLiteral("the chosen creature can't be copied: %1").arg(blocked));
        }
        out.kind = EffectEnterCopyOutcome::Kind::Copy;
        out.copiedName = copiedName;
        return out;
    }
    return out;
}

/// t8-958b: applies the live Effects' enter-as-a-copy lines (`EffectEnterCopyLine`) to @p card as it enters. Each
/// Effect applies once per card (`effcopy:<effectId>` in the plan) and is retired when the entry commits, so every
/// card of the one event copies and a later entry does not; a refused event uses the Effect up too. False when the card
/// must stay manual (a refusal is shown).
static bool applyEffectEnterCopy(Server_Game *game,
                                 const rules::CardScriptLibrary &library,
                                 Server_Player *controller,
                                 Server_Card *card,
                                 const rules::CardFace *face,
                                 EnterPlan &plan,
                                 GameEventStorage &ges)
{
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(game, library)) {
        const QString key = QStringLiteral("effcopy:%1").arg(source.effectId);
        if (plan.usedLines.contains(key)) {
            continue;
        }
        const rules::CardFacts facts =
            serverrules::factsOf(library, card, controller == source.controller, card == source.card);
        const EffectEnterCopyOutcome outcome = effectEnterCopyForSource(game, library, face, source, facts);
        if (outcome.kind == EffectEnterCopyOutcome::Kind::None) {
            continue;
        }
        // The event uses the Effect up whether the copy is applied here or left to the players (CR 614.5).
        const auto useUp = [&]() {
            plan.usedLines.insert(outcome.key);
            if (!plan.retireEffectIds.contains(outcome.effectId)) {
                plan.retireEffectIds.append(outcome.effectId);
            }
        };
        if (outcome.kind == EffectEnterCopyOutcome::Kind::Refused) {
            emitPreMoveRefusal(game, controller, card,
                               {outcome.reason, QStringLiteral("enters as a copy"), QStringLiteral("enter-copy")}, ges);
            useUp();
            plan.manualFallback = true;
            plan.copyManualFallback = true;
            return false;
        }
        ResolveRecord record;
        record.noSpell = true;
        record.spellName = QStringLiteral("Enters as a copy");
        record.casterPlayerId = controller->getPlayerId();
        effecthandlers::applyCloneCopy(card, controller, outcome.copiedName, ges, record.steps);
        if (game->enterWorkCollector() || game->getActiveResolveRecord()) {
            game->recordEnterWork(record);
        } else {
            game->pushResolveRecord(record);
        }
        useUp();
        ++plan.copyCount;
    }
    return true;
}

std::optional<PendingResolve> EnterBatch::evaluateCopyOrChoiceOrDevour(Server_Game *game,
                                                                       const rules::CardScriptLibrary &library,
                                                                       Server_Player *controller,
                                                                       Server_Card *card,
                                                                       EnterPlan &plan,
                                                                       GameEventStorage &ges)
{
    if (!plan.etbResetDone) {
        card->resetOnEnterBattlefield();
        plan.etbResetDone = true;
    }
    if ((plan.manualFallback && !plan.onlyHostLeft) || card->getFaceDown()) {
        return std::nullopt;
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    if (!face) {
        return std::nullopt;
    }
    if (plan.copyCount >= 16) {
        return std::nullopt;
    }

    // CR 616.1d: update back-face-up status for the profile currently evaluated.
    plan.backFaceUp = !card->getActiveFace().isEmpty();
    const QString prof = profileKey(*face, plan);
    const bool etbVetoed = rules::checkSupport(*face).etbVetoed;
    const EnterLookahead lookahead =
        evaluateEnterLookahead(game, library, controller, card, face, nullptr, &plan, enteringWith(game, card));

    // CR 303.4f: an Aura entering the battlefield without being cast chooses what it enchants. Asked last.
    const auto askAuraHost = [&]() -> std::optional<PendingResolve> {
        const QString hostKey = QStringLiteral("attachHost:%1").arg(prof);
        if (!plan.usedLines.contains(hostKey)) {
            if (std::optional<PendingResolve> q = auraHostPrompt(game, library, controller, card)) {
                plan.pendingLineKey = hostKey;
                return q;
            }
            plan.usedLines.insert(hostKey); // nothing to ask, now or after a re-evaluation
        }
        return std::nullopt;
    };

    if (plan.onlyHostLeft) {
        return askAuraHost();
    }

    // CR 616.1c: an Effect's "the next time a creature or planeswalker enters, it enters as a copy of <the chosen
    // creature>" (Mystic Reflection) applies to every matching card of this event before the card's own lines.
    const int copiesBefore = plan.copyCount;
    if (!applyEffectEnterCopy(game, library, controller, card, face, plan, ges)) {
        return std::nullopt;
    }
    if (plan.copyCount != copiesBefore) {
        // CR 614.12 / 616.1f: the copy is what enters, so re-read its face before any other enter replacement.
        return evaluateCopyOrChoiceOrDevour(game, library, controller, card, plan, ges);
    }

    // CR 616.1c: enters-as-a-copy precedes other enter replacements so CR 616.1f re-evaluates the copied profile.
    const QString copyKey = QStringLiteral("copy:%1").arg(prof);
    if (!plan.usedLines.contains(copyKey)) {
        const rules::EtbCopySpec copySpec = rules::EtbCopySpec::parse(*face);
        if (copySpec.present && !etbVetoed) {
            if (lookahead.losesOwnEtbAbilities()) {
                plan.usedLines.insert(copyKey);
            } else if (lookahead.abilityLossUncertain()) {
                emitPreMoveRefusal(
                    game, controller, card,
                    {lookahead.uncertaintyReason, QStringLiteral("enters as a copy"), QStringLiteral("enter-copy")},
                    ges);
                plan.usedLines.insert(copyKey);
                plan.manualFallback = true;
                plan.copyManualFallback = true;
                return std::nullopt;
            }
        }
        if (!plan.usedLines.contains(copyKey)) {
            bool settled = false;
            bool refused = false;
            if (std::optional<PendingResolve> q =
                    evaluateEtbCopyPrompt(game, library, controller, card, ges, settled, refused)) {
                plan.pendingLineKey = copyKey;
                return q;
            }
            if (settled) {
                plan.usedLines.insert(copyKey);
            }
            if (refused) {
                plan.manualFallback = true;
                plan.copyManualFallback = true;
                return std::nullopt;
            }
        }
    }

    // CR 616.1e: "As ~ enters, choose color / type" precedes effects that read the choice (including Devour/counters).
    const QString chooseKey = QStringLiteral("choose:%1").arg(prof);
    if (!plan.usedLines.contains(chooseKey)) {
        const rules::EtbChooseSpec chooseSpec = rules::EtbChooseSpec::parse(*face);
        if (chooseSpec.present) {
            if (lookahead.losesOwnEtbAbilities() || !choiceMayApply(chooseSpec, lookahead.facts)) {
                plan.usedLines.insert(chooseKey);
            } else if (lookahead.abilityLossUncertain()) {
                emitPreMoveRefusal(game, controller, card,
                                   {chooseSpec.refusalReason(card->getName(), lookahead.uncertaintyReason),
                                    QStringLiteral("enters with a choice"), QStringLiteral("enter-copy")},
                                   ges);
                plan.usedLines.insert(chooseKey);
                plan.manualFallback = true;
                plan.onlyHostLeft = true;
                return askAuraHost();
            }
        }
        if (!plan.usedLines.contains(chooseKey)) {
            bool settled = false;
            bool refused = false;
            if (std::optional<PendingResolve> q =
                    evaluateEtbChoicePrompt(game, library, controller, card, ges, settled, refused)) {
                plan.pendingLineKey = chooseKey;
                return q;
            }
            if (settled) {
                plan.usedLines.insert(chooseKey);
            }
            if (refused) {
                plan.manualFallback = true;
                plan.onlyHostLeft = true;
                return askAuraHost();
            }
        }
    }

    // CR 616.1e: Devour sacrifices and counters.
    const QString devourKey = QStringLiteral("devour:%1").arg(prof);
    if (!plan.usedLines.contains(devourKey)) {
        const rules::EtbDevour parsed = rules::EtbDevour::parseFace(*face);
        const bool hasDevour = !parsed.unsupported.isEmpty() || parsed.isValid();
        if (hasDevour && !etbVetoed) {
            if (lookahead.losesOwnEtbAbilities()) {
                plan.usedLines.insert(devourKey);
            } else if (lookahead.abilityLossUncertain()) {
                emitPreMoveRefusal(
                    game, controller, card,
                    {lookahead.uncertaintyReason, QStringLiteral("devours"), QStringLiteral("enter-copy")}, ges);
                plan.usedLines.insert(devourKey);
                plan.manualFallback = true;
                return std::nullopt;
            }
        }
        if (!plan.usedLines.contains(devourKey)) {
            bool settled = false;
            bool refused = false;
            if (std::optional<PendingResolve> q =
                    evaluateEtbDevourPrompt(game, library, controller, card, ges, settled, refused)) {
                plan.pendingLineKey = devourKey;
                return q;
            }
            if (settled) {
                plan.usedLines.insert(devourKey);
            }
            if (refused) {
                plan.manualFallback = true;
                return std::nullopt;
            }
        }
    }

    // BACKUP: the enters trigger's target and counters (and the abilities it grants), asked like the other enters
    // choices so it is part of the entry's undo unit.
    const QString backupKey = QStringLiteral("backup:%1").arg(prof);
    if (!plan.usedLines.contains(backupKey)) {
        bool hasBackup = false;
        for (const QString &kw : face->keywords) {
            const rules::EtbBackup parsed = rules::EtbBackup::parse(kw);
            if (!parsed.unsupported.isEmpty() || parsed.isValid()) {
                hasBackup = true;
                break;
            }
        }
        if (hasBackup && !etbVetoed) {
            if (lookahead.losesOwnEtbAbilities()) {
                plan.usedLines.insert(backupKey);
            } else if (lookahead.abilityLossUncertain()) {
                emitPreMoveRefusal(
                    game, controller, card,
                    {lookahead.uncertaintyReason, QStringLiteral("enters with Backup"), QStringLiteral("enter-copy")},
                    ges);
                plan.usedLines.insert(backupKey);
                plan.manualFallback = true;
                return std::nullopt;
            }
        }
        if (!plan.usedLines.contains(backupKey)) {
            bool settled = false;
            bool refused = false;
            if (std::optional<PendingResolve> q =
                    evaluateEtbBackupPrompt(game, library, controller, card, ges, settled, refused)) {
                plan.pendingLineKey = backupKey;
                return q;
            }
            if (settled) {
                plan.usedLines.insert(backupKey);
            }
            if (refused) {
                plan.manualFallback = true;
                return std::nullopt;
            }
        }
    }

    // PAY-BEFORE: sacrifice <N> permanents or the card goes to the graveyard (Lotus Vale family). Asked after the
    // other enters choices so a copy or a chosen form is already applied.
    const QString payBeforeKey = QStringLiteral("paybefore:%1").arg(prof);
    if (!plan.usedLines.contains(payBeforeKey)) {
        bool settled = false;
        bool refused = false;
        if (std::optional<PendingResolve> q =
                evaluateEtbPayBeforePrompt(game, library, controller, card, ges, settled, refused)) {
            plan.pendingLineKey = payBeforeKey;
            return q;
        }
        if (settled) {
            plan.usedLines.insert(payBeforeKey);
        }
        if (refused) {
            plan.manualFallback = true;
            return std::nullopt;
        }
    }

    return askAuraHost();
}

std::optional<PendingResolve> EnterBatch::evaluateTapAndUntap(Server_Game *game,
                                                              const rules::CardScriptLibrary &library,
                                                              Server_Player *controller,
                                                              Server_Card *card,
                                                              const rules::CardFace &face,
                                                              const QSet<const Server_Card *> &enteringSet,
                                                              EnterPlan &plan,
                                                              GameEventStorage &ges)
{
    const QString prof = profileKey(face, plan);
    const bool etbVetoed = rules::checkSupport(face).etbVetoed;
    const EnterLookahead lookahead =
        evaluateEnterLookahead(game, library, controller, card, &face, nullptr, &plan, enteringSet);
    const bool ownAbilitiesLost = lookahead.losesOwnEtbAbilities();
    const bool ownAbilitiesUncertain = lookahead.abilityLossUncertain();

    const QString noUntapKey = QStringLiteral("selfDoesntUntap:%1").arg(prof);
    if (!etbVetoed && !plan.usedLines.contains(noUntapKey) && hasSelfDoesntUntap(face)) {
        if (ownAbilitiesLost) {
            plan.usedLines.insert(noUntapKey);
        } else if (ownAbilitiesUncertain) {
            plan.usedLines.insert(noUntapKey);
            plan.manualFallback = true;
            emitPreMoveRefusal(
                game, controller, card,
                {lookahead.uncertaintyReason, QStringLiteral("doesn't untap"), QStringLiteral("enter-copy")}, ges);
        } else {
            plan.doesntUntap = true;
            plan.usedLines.insert(noUntapKey);
        }
    }

    if (plan.manualTapped) {
        plan.finalTapped = true;
        plan.tapDecided = true;
        return std::nullopt;
    }
    if (plan.tapDecided) {
        return std::nullopt;
    }

    const QList<Server_Player *> live = serverrules::livePlayers(game);
    const std::shared_ptr<const rules::TurnHistory> enterHistory = serverrules::turnHistoryFor(game);
    const auto factsFn = [&](const Server_Player *holderPlayer, const Server_Card *holder) {
        return holderFactsForLookahead(lookahead, library, controller, holderPlayer, card, holder);
    };
    bool extTappedUnknown = false;
    QList<int> selfExileIds;
    const bool extTapped = entersTappedByLine(game, library, live, card, controller, enteringSet, &extTappedUnknown,
                                              factsFn, &selfExileIds);
    bool extUntappedUnreadable = false;
    const bool extUntapped =
        entersUntappedByLine(game, library, live, card, controller, enteringSet, extUntappedUnreadable, factsFn);
    const auto settleSelfExile = [&]() {
        if (extTapped && !extUntapped && plan.finalTapped) {
            plan.retireEffectIds.append(selfExileIds);
        }
    };

    const QString selfTapKey = QStringLiteral("selfEntersTapped:%1").arg(prof);
    const QString selfUnlessLifeKey = QStringLiteral("selfUnlessLife:%1").arg(prof);
    const QString selfUnlessRevealKey = QStringLiteral("selfUnlessReveal:%1").arg(prof);

    bool selfTapped = false;
    int tapUnlessLife = 0;
    std::optional<rules::ReplacementSpec::EnterTapped> tapUnlessReveal; // a copy: the parsed line ends with its pass
    bool selfTapUncertain = false;
    if (!etbVetoed && !ownAbilitiesLost) {
        if (ownAbilitiesUncertain) {
            selfTapUncertain = hasSelfEntersTapped(face, plan, prof);
        } else {
            for (const rules::ScriptAbility &r : face.replacements) {
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(face, r);
                rules::ReplacementSpec::EnterTapped scratch;
                const rules::ReplacementSpec::EnterTapped *et = selfTapCondition(spec, scratch);
                if (!et) {
                    continue;
                }
                const EnterLineGate gate = selfEnterLineGate(spec, qobject_cast<const Server_Card *>(plan.card.data()),
                                                             lookahead.facts, enterHistory.get());
                if (gate == EnterLineGate::No) {
                    continue;
                }
                if (gate == EnterLineGate::Unknown) {
                    selfTapUncertain = true;
                    continue;
                }
                if (et->mode == rules::ReplacementSpec::EnterTapped::UnlessPayLife) {
                    if (!plan.usedLines.contains(selfUnlessLifeKey) && et->payLife > tapUnlessLife) {
                        tapUnlessLife = et->payLife;
                    }
                } else if (et->mode == rules::ReplacementSpec::EnterTapped::UnlessReveal ||
                           et->mode == rules::ReplacementSpec::EnterTapped::UnlessRevealOrControl) {
                    if (!plan.usedLines.contains(selfUnlessRevealKey) && !tapUnlessReveal) {
                        tapUnlessReveal = *et;
                    }
                } else {
                    bool unknown = false;
                    if (!plan.usedLines.contains(selfTapKey) &&
                        selfEnterConditionHolds(*et, face, library, live, game, controller, card, enteringSet,
                                                game->getActivePlayer(), {}, &unknown)) {
                        selfTapped = true;
                    } else if (unknown) {
                        selfTapUncertain = true;
                        break;
                    }
                }
            }
        }
    }

    // F2-6: unreadable EntersUntappedLine keeps tapping manual (never taps or asks Shock/Snarl).
    if (!extUntapped && extUntappedUnreadable) {
        if (plan.effectTapped || extTapped || selfTapped || tapUnlessLife > 0 || tapUnlessReveal.has_value()) {
            TapOrderLine unknownLine{1, TapOrderLine::Kind::ExtUntappedUnreadable, QStringLiteral("extUntapUnknown"), 0,
                                     false};
            const auto unknownRes = runTapOrder({plan.effectTapped, 0, false}, {unknownLine});
            if (unknownRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unknown) {
                recordUntappedGap(game, card, plan);
            }
        }
        plan.finalTapped = plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessLifeKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        return std::nullopt;
    }

    if (extTappedUnknown || (!extUntapped && !extTapped && selfTapUncertain)) {
        const QString reason = !lookahead.uncertaintyReason.isEmpty()
                                   ? lookahead.uncertaintyReason
                                   : QStringLiteral("static interaction on enters-tapped replacement is uncertain");
        emitPreMoveRefusal(game, controller, card, {reason, QStringLiteral("enters tapped"), QStringLiteral("enter")},
                           ges);
        plan.finalTapped = plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessLifeKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.manualFallback = true;
        plan.tapDecided = true;
        return std::nullopt;
    }

    QList<TapOrderLine> baseLines;
    if (selfTapped) {
        baseLines.append({0, TapOrderLine::Kind::SelfTapped, QStringLiteral("selfTap"), 0, false});
    }
    if (extTapped) {
        baseLines.append({1, TapOrderLine::Kind::ExtTapped, QStringLiteral("extTap"), 0, false});
    }
    if (extUntapped) {
        baseLines.append({1, TapOrderLine::Kind::ExtUntapped, QStringLiteral("extUntap"), 0, false});
    }
    const TapOrderState start{plan.effectTapped, 0, false};

    if (tapUnlessLife > 0) {
        QList<TapOrderLine> declineLines = baseLines;
        declineLines.append({0, TapOrderLine::Kind::SelfUnlessLife, selfUnlessLifeKey, tapUnlessLife, false});
        const auto declineRes = runTapOrder(start, declineLines);
        const bool canPay = controller->hasLifeCounter() &&
                            serverrules::payableLife(controller, rules::LifePayment::NotACost) >= tapUnlessLife;
        if (canPay) {
            QList<TapOrderLine> payLines = baseLines;
            payLines.append({0, TapOrderLine::Kind::SelfUnlessLife, selfUnlessLifeKey, tapUnlessLife, true});
            const auto payRes = runTapOrder(start, payLines);
            if (declineRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                payRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                !betterTapState(declineRes.state, payRes.state)) {
                plan.pendingLineKey = selfUnlessLifeKey;
                const int playerId = controller->getPlayerId();
                PendingResolve pending;
                pending.casterId = playerId;
                pending.responderId = playerId;
                pending.cardId = card->getId();
                pending.cardName = card->getName();
                pending.enterTapUnlessLife = tapUnlessLife;
                pending.spec = twoOptionPrompt(
                    PromptSpec::UnlessPay, playerId,
                    QStringLiteral("Pay %1 life so %2 enters untapped?").arg(tapUnlessLife).arg(card->getName()),
                    QStringLiteral("pay"), QStringLiteral("decline"), QStringLiteral("Pay %1 life").arg(tapUnlessLife),
                    QStringLiteral("Enter tapped"));
                pending.spec.min = 1;
                pending.spec.max = 1;
                return pending;
            }
        }
        plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                               ? declineRes.state.tapped
                               : plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessLifeKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        settleSelfExile();
        return std::nullopt;
    }

    if (tapUnlessReveal) {
        QList<TapOrderLine> declineLines = baseLines;
        declineLines.append({0, TapOrderLine::Kind::SelfUnlessReveal, selfUnlessRevealKey, 0, false});
        const auto declineRes = runTapOrder(start, declineLines);
        // A matching permanent already controlled makes the choice free: no prompt.
        if (tapUnlessReveal->mode == rules::ReplacementSpec::EnterTapped::UnlessRevealOrControl &&
            controlsMatching(library, controller, tapUnlessReveal->selector)) {
            QList<TapOrderLine> freeLines = baseLines;
            freeLines.append({0, TapOrderLine::Kind::SelfUnlessReveal, selfUnlessRevealKey, 0, true});
            const auto freeRes = runTapOrder(start, freeLines);
            plan.finalTapped =
                freeRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique ? freeRes.state.tapped : false;
            plan.usedLines.insert(selfTapKey);
            plan.usedLines.insert(selfUnlessRevealKey);
            plan.tapDecided = true;
            settleSelfExile();
            return std::nullopt;
        }
        const QList<std::pair<QString, QString>> choices =
            revealCandidates(library, controller, tapUnlessReveal->selector);
        if (!choices.isEmpty()) {
            QList<TapOrderLine> revealLines = baseLines;
            revealLines.append({0, TapOrderLine::Kind::SelfUnlessReveal, selfUnlessRevealKey, 0, true});
            const auto revealRes = runTapOrder(start, revealLines);
            if (declineRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                revealRes.kind != effectsupport::OrderResult<TapOrderState>::Kind::Unique ||
                !betterTapState(declineRes.state, revealRes.state)) {
                plan.pendingLineKey = selfUnlessRevealKey;
                const int playerId = controller->getPlayerId();
                PendingResolve pending;
                pending.casterId = playerId;
                pending.responderId = playerId;
                pending.cardId = card->getId();
                pending.cardName = card->getName();
                pending.enterTapUnlessReveal = true;
                pending.spec.hidesAmounts = true;
                pending.spec.kind = PromptSpec::UnlessPay;
                pending.spec.responderId = playerId;
                pending.spec.min = 1;
                pending.spec.max = 1;
                pending.spec.text =
                    QStringLiteral("Reveal a card from your hand so %1 enters untapped?").arg(card->getName());
                for (const auto &choice : choices) {
                    pending.spec.options.append({choice.first, choice.second});
                }
                pending.spec.options.append({QStringLiteral("decline"), QStringLiteral("Enter tapped")});
                return pending;
            }
        }
        plan.finalTapped = declineRes.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique
                               ? declineRes.state.tapped
                               : plan.effectTapped;
        plan.usedLines.insert(selfTapKey);
        plan.usedLines.insert(selfUnlessRevealKey);
        plan.tapDecided = true;
        settleSelfExile();
        return std::nullopt;
    }

    const auto res = runTapOrder(start, baseLines);
    plan.finalTapped =
        res.kind == effectsupport::OrderResult<TapOrderState>::Kind::Unique ? res.state.tapped : plan.effectTapped;
    plan.usedLines.insert(selfTapKey);
    plan.tapDecided = true;
    settleSelfExile();
    return std::nullopt;
}

void EnterBatch::applyNonInteractive(Server_Game *game,
                                     const rules::CardScriptLibrary &library,
                                     Server_Player *controller,
                                     Server_Card *card,
                                     EnterPlan &plan,
                                     const QSet<const Server_Card *> &enteringSet,
                                     GameEventStorage &ges,
                                     QList<ResolveUndoStep> *undoSteps)
{
    Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!controller || !table || controller->getConceded() || !table->getCards().contains(card) ||
        card->getFaceDown() || card->isOfferedTrigger()) {
        return;
    }
    turnNightFaceUpOnEntry(game, library, controller, card, ges);
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    if (!face) {
        return;
    }
    if (!plan.etbResetDone) {
        card->resetOnEnterBattlefield();
        plan.etbResetDone = true;
    }
    EnterLookahead lookahead;
    {
        serverrules::BoardEvalScope evalScope(game, library);
        if (!plan.tapDecided) {
            evaluateTapAndUntap(game, library, controller, card, *face, enteringSet, plan, ges);
        }
        lookahead = evaluateEnterLookahead(game, library, controller, card, face, nullptr, &plan, enteringSet);
    }
    const bool ownAbilitiesLost = lookahead.losesOwnEtbAbilities();
    const bool ownAbilitiesUncertain = lookahead.abilityLossUncertain();
    const rules::CardFace effectiveSelfFace =
        (ownAbilitiesLost || ownAbilitiesUncertain) ? strippedFaceCopy(*face) : *face;

    const QList<Server_Player *> live = serverrules::livePlayers(game);
    const QString prof = profileKey(*face, plan);
    const int playerId = controller->getPlayerId();

    // Commit F2-6 tap/untap result silently when overriding effectTapped (EntersUntappedLine vs
    // Tapped$/IntoPlayTapped).
    if (plan.finalTapped) {
        if (!card->getTapped()) {
            enterTapped(controller, card, ges);
            serverrules::invalidateActiveEvalCache(game);
        }
    } else if (!plan.manualTapped && card->getTapped()) {
        mutators::setCardTapped(controller, ges, card, false, false);
        serverrules::invalidateActiveEvalCache(game);
    }

    // S2a2: a once-only enter line that applied retires its Effect (the body's self-exile tail).
    if (!plan.retireEffectIds.isEmpty()) {
        for (int effectId : plan.retireEffectIds) {
            ResolveUndoStep step;
            if (effectsupport::retireEffectStatic(game, effectId, step) && undoSteps) {
                undoSteps->append(step);
            }
        }
        plan.retireEffectIds.clear();
    }

    // PW-LOYALTY: planeswalker starting loyalty adds onto any arrival/WithCounters loyalty (CR 614.5 usedLines).
    const QString loyaltyKey = QStringLiteral("pwLoyalty:%1").arg(prof);
    // T1b: a battle's `Defense:` is read into the same field and enters as defense counters.
    const QStringList enteringTypes = face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    const bool enteringBattle = enteringTypes.contains(QStringLiteral("Battle"));
    if (!plan.usedLines.contains(loyaltyKey) && !face->loyalty.isEmpty() &&
        (enteringTypes.contains(QStringLiteral("Planeswalker")) || enteringBattle)) {
        bool loyaltyOk = false;
        const int startLoyalty = face->loyalty.trimmed().toInt(&loyaltyOk);
        if (loyaltyOk && startLoyalty > 0) {
            plan.usedLines.insert(loyaltyKey);
            const int landing = effectsupport::replacedCounterCount(
                library, live, card, controller, enteringBattle ? QStringLiteral("defense") : QStringLiteral("loyalty"),
                startLoyalty, controller, enteringSet);
            effecthandlers::addCounters(ges, controller, table, card,
                                        enteringBattle ? QStringLiteral("defense") : QStringLiteral("loyalty"), landing,
                                        undoSteps);
        }
    }

    const bool etbVetoed = rules::checkSupport(*face).etbVetoed;
    if (!etbVetoed) {
        const QString etbCountersKey = QStringLiteral("etbCounters:%1").arg(prof);
        if (!plan.usedLines.contains(etbCountersKey)) {
            plan.usedLines.insert(etbCountersKey);
            if (ownAbilitiesUncertain && hasSelfEtbCountersOrPrepared(*face, hasPrepareSpell(&library, card))) {
                plan.manualFallback = true;
                emitPreMoveRefusal(
                    game, controller, card,
                    {lookahead.uncertaintyReason, QStringLiteral("enters with counters"), QStringLiteral("enter-copy")},
                    ges);
            }
            applyEtbCounters(game, library, controller, card, effectiveSelfFace, ges, enteringSet);
        }

        // EFFECT-REMEMBERED: RememberedEntersWithCounters adds per replacement source (CR 614.5 usedLines).
        // A permanent's own `ActiveZones$ Battlefield` line about the other cards entering is one more source here.
        QList<serverrules::EffectReplacementSource> enterSources = serverrules::effectReplacementSources(game, library);
        const int effectSourceCount = enterSources.size();
        // t8-996: the grantor and svar behind a granted line held by a permanent (enterSources index -> origin).
        QHash<int, QPair<const Server_Card *, QString>> grantedOrigin;
        // StaticGrants judges every permanent's ability loss, which is slow when many cards enter. Build it only when a
        // permanent's text can grant a replacement line; a swapped text box is not in the printed face read below.
        bool mayGrantLines = !game->textBoxSwaps().isEmpty();
        for (Server_Player *holderPlayer : live) {
            Server_CardZone *holderZone = holderPlayer->getZones().value(ZoneNames::TABLE);
            for (const Server_Card *holder : holderZone ? holderZone->getCards() : QList<Server_Card *>()) {
                if (holder == card || enteringSet.contains(holder) || !serverrules::exists(holder) ||
                    holder->getFaceDown() || holder->isOfferedTrigger()) {
                    continue;
                }
                const rules::CardFace *holderFace = serverrules::printedFaceOf(library, holder);
                if (!holderFace) {
                    continue;
                }
                for (const rules::ScriptAbility &line : holderFace->statics) {
                    mayGrantLines = mayGrantLines || line.has(QStringLiteral("AddReplacementEffect")) ||
                                    line.has(QStringLiteral("AddReplacementEffects"));
                }
                bool holdsLine = false;
                for (const rules::ScriptAbility &r : holderFace->replacements) {
                    const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*holderFace, r);
                    holdsLine = holdsLine || (spec.kind == rules::ReplacementSpec::RememberedEntersWithCounters &&
                                              spec.rememberedCounters.battlefieldHeld);
                }
                if (!holdsLine) {
                    continue;
                }
                const ExistingLossResult holderLoss = existingCardLoss(game, library, holder, enteringSet);
                if (holderLoss.kind == AbilityLossKind::Lost || holderLoss.losesIntrinsic) {
                    continue;
                }
                if (holderLoss.kind == AbilityLossKind::Unknown || holderLoss.intrinsicUncertain) {
                    plan.manualFallback = true;
                    emitPreMoveRefusal(game, controller, card,
                                       {QStringLiteral("whether a permanent still has its enters-with-counters line "
                                                       "is not known"),
                                        QStringLiteral("enters with counters"), QStringLiteral("enter")},
                                       ges);
                    continue;
                }
                serverrules::EffectReplacementSource held;
                held.controller = holderPlayer;
                held.card = holder;
                held.face = holderFace;
                held.lines = holderFace->replacements;
                enterSources.append(held);
            }
        }
        // t8-996: a `Continuous | AddReplacementEffect$` line granted to a battlefield permanent is that permanent's
        // own line ("Other creatures you control enter with an additional counter"): same checks, held by the receiver.
        // A grantor entering together with this card grants nothing yet (CR 614.12), so mayGrantLines need not see it.
        std::optional<StaticGrants> grants;
        if (mayGrantLines) {
            grants.emplace(game, library, false, false, false, false, true);
            if (!grants->empty()) {
                for (Server_Player *holderPlayer : live) {
                    Server_CardZone *holderZone = holderPlayer->getZones().value(ZoneNames::TABLE);
                    for (const Server_Card *holder : holderZone ? holderZone->getCards() : QList<Server_Card *>()) {
                        if (holder == card || enteringSet.contains(holder) || !serverrules::exists(holder) ||
                            holder->getFaceDown() || holder->isOfferedTrigger()) {
                            continue;
                        }
                        for (const GrantedStatic &granted : grants->of(holder)) {
                            if (!granted.face || !granted.ability.isValid() ||
                                (granted.grantor && enteringSet.contains(granted.grantor))) {
                                continue; // a grantor entering together with this card is not there yet (CR 614.12)
                            }
                            const rules::ReplacementSpec &grantedSpec =
                                rules::cachedReplacementSpec(*granted.face, granted.ability);
                            if (grantedSpec.kind != rules::ReplacementSpec::RememberedEntersWithCounters ||
                                !grantedSpec.rememberedCounters.battlefieldHeld) {
                                continue;
                            }
                            if (!grantedSpec.rememberedCounters.needsRemembered) {
                                // A line that cannot apply to this card needs no ability-loss answer.
                                const rules::CardFacts judged =
                                    holderFactsForLookahead(lookahead, library, controller, holderPlayer, card, holder);
                                if (grantedSpec.rememberedCounters.validCard.matches(judged) == rules::Match::No) {
                                    continue;
                                }
                            }
                            const ExistingLossResult holderLoss = existingCardLoss(game, library, holder, enteringSet);
                            if (granted.uncertain || holderLoss.kind != AbilityLossKind::None ||
                                holderLoss.losesIntrinsic || holderLoss.intrinsicUncertain) {
                                // Whether the grant outlives a loss of abilities (CR 613.7) is not worked out here.
                                plan.manualFallback = true;
                                emitPreMoveRefusal(game, controller, card,
                                                   {QStringLiteral("whether a granted enters-with-counters line "
                                                                   "still applies is not known"),
                                                    QStringLiteral("enters with counters"), QStringLiteral("enter")},
                                                   ges);
                                continue;
                            }
                            serverrules::EffectReplacementSource held;
                            held.controller = holderPlayer;
                            held.card = holder;
                            held.face = granted.face;
                            held.lines = {granted.ability};
                            grantedOrigin.insert(enterSources.size(), {granted.grantor, granted.svar});
                            enterSources.append(held);
                        }
                    }
                }
            }
        }
        for (int sourceIdx = 0; sourceIdx < enterSources.size(); ++sourceIdx) {
            const serverrules::EffectReplacementSource &source = enterSources.at(sourceIdx);
            const bool heldByPermanent = sourceIdx >= effectSourceCount;
            for (int rIdx = 0; rIdx < source.lines.size(); ++rIdx) {
                const rules::ScriptAbility &r = source.lines.at(rIdx);
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*source.face, r);
                if (spec.kind != rules::ReplacementSpec::RememberedEntersWithCounters ||
                    spec.rememberedCounters.battlefieldHeld != heldByPermanent) {
                    continue;
                }
                const rules::ReplacementSpec::RememberedCounters &read = spec.rememberedCounters;
                rules::CardFacts facts =
                    holderFactsForLookahead(lookahead, library, controller, source.controller, card, source.card);
                if (read.needsRemembered) {
                    if (source.remembered.isEmpty()) {
                        // Nothing is remembered, so the selector cannot be judged: reading the empty set as "No"
                        // would drop the counters silently. Refuse, but only when the line could apply at all.
                        rules::CardFacts asRemembered = facts;
                        asRemembered.rememberedKnown = true;
                        asRemembered.isRemembered = true;
                        if (read.validCard.matches(asRemembered) == rules::Match::No) {
                            continue;
                        }
                        plan.manualFallback = true;
                        emitPreMoveRefusal(game, controller, card,
                                           {QStringLiteral("the cards this Effect remembered are not known"),
                                            QStringLiteral("enters with counters"), QStringLiteral("enter")},
                                           ges);
                        continue;
                    }
                    if (!source.remembered.contains(card)) {
                        continue;
                    }
                    facts.rememberedKnown = true;
                    facts.isRemembered = true;
                }
                if (read.effectSource && card != source.card) {
                    continue;
                }
                if (read.validCard.matches(facts) != rules::Match::Yes) {
                    continue;
                }
                int baseAmount = read.counterNum;
                if (!read.counterExpr.isEmpty()) {
                    std::optional<int> computed;
                    if (heldByPermanent) {
                        // Read against the board with the entering card as the cast spell (its own mana record).
                        EffectPlanContext ctx = effectsupport::makePlanContext(game, library, source.controller, card,
                                                                               const_cast<Server_Card *>(source.card),
                                                                               &source.face->svars, live);
                        ctx.excludeFromBoard = enteringSet;
                        int value = 0;
                        if (effectsupport::evalAmount(read.counterExpr, ctx, &value)) {
                            computed = value;
                        }
                    } else {
                        computed = enterCounterAmount(source, read.counterExpr, library, controller);
                    }
                    if (!computed) {
                        plan.manualFallback = true;
                        emitPreMoveRefusal(game, controller, card,
                                           {QStringLiteral("a counter amount this Effect computes is not readable"),
                                            QStringLiteral("enters with counters"), QStringLiteral("enter")},
                                           ges);
                        continue;
                    }
                    baseAmount = *computed;
                }
                bool applied = false;
                for (const QString &counterType : read.counterTypes) {
                    QString key =
                        QStringLiteral("rememberedCounters:%1:%2:%3")
                            .arg(reinterpret_cast<quintptr>(heldByPermanent ? static_cast<const void *>(source.card)
                                                                            : static_cast<const void *>(source.face)))
                            .arg(rIdx)
                            .arg(counterType);
                    if (grantedOrigin.contains(sourceIdx)) {
                        const auto &origin = grantedOrigin.value(sourceIdx);
                        key += QStringLiteral(":granted:%1:%2")
                                   .arg(reinterpret_cast<quintptr>(origin.first))
                                   .arg(origin.second);
                    }
                    if (plan.usedLines.contains(key)) {
                        continue;
                    }
                    plan.usedLines.insert(key);
                    const int amount = effectsupport::replacedCounterCount(library, live, card, controller, counterType,
                                                                           baseAmount, controller, enteringSet);
                    effecthandlers::addCounters(ges, controller, table, card, counterType, amount, undoSteps);
                    applied = true;
                }
                if (applied) {
                    bool tapNow = read.tapAfter;
                    if (tapNow && !read.tapCheckSvar.isEmpty()) {
                        const std::optional<int> gate = enterCounterAmount(
                            source, source.face->svars.value(read.tapCheckSvar), library, controller);
                        if (!gate) {
                            plan.manualFallback = true;
                            emitPreMoveRefusal(game, controller, card,
                                               {QStringLiteral("a tap condition this Effect computes is not readable"),
                                                QStringLiteral("enters tapped"), QStringLiteral("enter")},
                                               ges);
                            tapNow = false;
                        } else {
                            tapNow = read.tapCompare.test(*gate, read.tapCompare.value);
                        }
                    }
                    if (tapNow) {
                        applyEnterTap(controller, card, ges, undoSteps);
                    }
                    applyEnterAnimate(game, controller, card, read.animateKeywords, read.animateStatics, undoSteps);
                }
                if (applied && read.afterSelfExile && undoSteps) {
                    ResolveUndoStep step;
                    if (effectsupport::retireEffectStatic(game, source.effectId, step)) {
                        undoSteps->append(step);
                    }
                }
            }
        }

        // Vivid and depletion counters attached to SelfEntersTapped apply even when EntersUntappedLine keeps it
        // untapped; keyed by line in usedLines so each applies at most once (CR 614.5).
        for (int rIdx = 0; rIdx < face->replacements.size(); ++rIdx) {
            const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*face, face->replacements.at(rIdx));
            if (spec.kind == rules::ReplacementSpec::SelfEntersTapped &&
                spec.enterTapped.mode == rules::ReplacementSpec::EnterTapped::Unconditional &&
                spec.enterTapped.counterCount > 0) {
                const QString vividKey = QStringLiteral("vividCounters:%1:%2").arg(prof).arg(rIdx);
                if (plan.usedLines.contains(vividKey)) {
                    continue;
                }
                plan.usedLines.insert(vividKey);
                if (ownAbilitiesLost) {
                    continue;
                }
                if (ownAbilitiesUncertain) {
                    plan.manualFallback = true;
                    emitPreMoveRefusal(game, controller, card,
                                       {lookahead.uncertaintyReason, QStringLiteral("enters with counters"),
                                        QStringLiteral("enter-copy")},
                                       ges);
                    continue;
                }
                const int amount =
                    effectsupport::replacedCounterCount(library, live, card, controller, spec.enterTapped.counterType,
                                                        spec.enterTapped.counterCount, controller, enteringSet);
                effecthandlers::addCounters(ges, controller, table, card, spec.enterTapped.counterType, amount,
                                            undoSteps);
            }
        }

        // A card's own enter-with-counters body (and the modifiers it chains: a conditional tap, decided above with
        // the other tap lines, and a permanent Animate).
        // One SelfEntersWithCounters line, read from @p lineFace's SVars: the entering card's own, or one a battlefield
        // static granted to it (CR 614.12: judged before the card is on the battlefield).
        const auto applySelfCounters = [&](const rules::ReplacementSpec &spec, const rules::CardFace &lineFace) {
            const rules::ReplacementSpec::RememberedCounters &read = spec.rememberedCounters;
            if (read.selfProps) {
                // `Card.Self+kicked` and the like: the line only applies when the entering card has the property.
                rules::CardFacts selfFacts = lookahead.facts;
                selfFacts.isSource = true;
                const rules::Match own = read.validCard.matches(selfFacts);
                if (own == rules::Match::No) {
                    return;
                }
                if (own == rules::Match::Unknown) {
                    plan.manualFallback = true;
                    emitPreMoveRefusal(game, controller, card,
                                       {QStringLiteral("a condition on the entering card is not known"),
                                        QStringLiteral("enters with counters"), QStringLiteral("enter")},
                                       ges);
                    return;
                }
            }
            int baseAmount = read.counterNum;
            if (read.counterReturnedMv) {
                // WEB-SLINGING: the mana value of the creature returned as the cast's cost, as it was (CR 608.2h).
                const auto &returned = card->getPaidReturned();
                bool known = returned.has_value() && !returned->isEmpty();
                baseAmount = 0;
                for (const rules::CardFacts &facts : returned.value_or(QList<rules::CardFacts>())) {
                    known = known && facts.cmcKnown;
                    baseAmount += facts.cmc;
                }
                if (!known) {
                    // No web-slinging record: manualFallback refuses the card's whole enter plan (every line, not
                    // just these counters), so the entry is played by hand rather than with a guessed amount.
                    plan.manualFallback = true;
                    emitPreMoveRefusal(game, controller, card,
                                       {QStringLiteral("the returned creature's mana value is not known"),
                                        QStringLiteral("enters with counters"), QStringLiteral("enter")},
                                       ges);
                    return;
                }
                // A mana value of 0 puts no counters (addCounters skips a zero amount), but the rest of the line, its
                // permanent Animate and follow-ups, still applies.
            }
            if (!read.counterExpr.isEmpty()) {
                EffectPlanContext ctx =
                    effectsupport::makePlanContext(game, library, controller, card, card, &lineFace.svars, live);
                ctx.excludeFromBoard = enteringSet;
                if (!effectsupport::evalAmount(read.counterExpr, ctx, &baseAmount)) {
                    plan.manualFallback = true;
                    emitPreMoveRefusal(game, controller, card,
                                       {QStringLiteral("a counter amount is not readable"),
                                        QStringLiteral("enters with counters"), QStringLiteral("enter")},
                                       ges);
                    return;
                }
            }
            // The rest of the body's chain (`followUpSvar`; Pharika's Spawn's reflexive trigger) is planned now, so a
            // chain the planner cannot read refuses before anything changes, and runs once the card is on the
            // battlefield with its counters (CR 603.12). Like a Moved body's follow-ups, it reads the face's SVars
            // with the replaced card named `Remembered`, which is the entering card.
            QList<std::shared_ptr<PlannedEffect>> followUps;
            if (!read.followUpSvar.isEmpty()) {
                rules::CardFace bodyFace = lineFace;
                bodyFace.svars = rules::replacementBodySvars(lineFace.svars);
                EffectPlanContext outer =
                    effectsupport::makePlanContext(game, library, controller, card, card, &bodyFace.svars, live);
                outer.ask = [](const PromptSpec &, QStringList &) { return false; };
                rules::ReplacementSpec tailSpec;
                tailSpec.runChain = rules::ReplacementSpec::RunChain{
                    QStringLiteral("SubAbility"), rules::ScriptAbility::parse(bodyFace.svars.value(read.followUpSvar)),
                    false};
                effecthandlers::ReplacementBodyRequest request{outer, card, controller, controller, bodyFace, tailSpec};
                request.enforceAllowList = false;
                request.seededRemembered = {card};
                const QString reason = effecthandlers::planReplacementBody(request, followUps);
                if (!reason.isEmpty() || followUps.isEmpty()) {
                    plan.manualFallback = true;
                    emitPreMoveRefusal(
                        game, controller, card,
                        {reason.isEmpty() ? QStringLiteral("its reflexive trigger is not readable") : reason,
                         QStringLiteral("enters with counters"), QStringLiteral("enter")},
                        ges);
                    return;
                }
            }
            for (const QString &counterType : read.counterTypes) {
                const int amount = effectsupport::replacedCounterCount(library, live, card, controller, counterType,
                                                                       baseAmount, controller, enteringSet);
                effecthandlers::addCounters(ges, controller, table, card, counterType, amount, undoSteps);
            }
            applyEnterAnimate(game, controller, card, read.animateKeywords, read.animateStatics, undoSteps);
            QList<ResolveUndoStep> discarded;
            for (const std::shared_ptr<PlannedEffect> &effect : followUps) {
                effect->execute(ges, undoSteps ? *undoSteps : discarded);
            }
        };
        for (int rIdx = 0; rIdx < face->replacements.size(); ++rIdx) {
            const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*face, face->replacements.at(rIdx));
            if (spec.kind != rules::ReplacementSpec::SelfEntersWithCounters) {
                continue;
            }
            const QString key = QStringLiteral("selfCounters:%1:%2").arg(prof).arg(rIdx);
            if (plan.usedLines.contains(key)) {
                continue;
            }
            plan.usedLines.insert(key);
            if (ownAbilitiesLost) {
                continue;
            }
            if (ownAbilitiesUncertain) {
                plan.manualFallback = true;
                emitPreMoveRefusal(
                    game, controller, card,
                    {lookahead.uncertaintyReason, QStringLiteral("enters with counters"), QStringLiteral("enter-copy")},
                    ges);
                continue;
            }
            applySelfCounters(spec, *face);
        }
        // t8-996 (CR 614.12): a battlefield static that grants this card a `Card.Self` enters-with-counters line
        // ("Commander creatures you own have 'This creature enters with an additional +1/+1 counter'").
        if (grants) {
            for (const GrantedStatic &granted :
                 grants->ofEntering(card, lookahead.facts, controller, card->getOwnerPlayerId(), enteringSet)) {
                if (!granted.face || !granted.ability.isValid()) {
                    continue;
                }
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*granted.face, granted.ability);
                if (spec.kind != rules::ReplacementSpec::SelfEntersWithCounters) {
                    continue;
                }
                const QString key = QStringLiteral("grantedSelfCounters:%1:%2:%3")
                                        .arg(prof)
                                        .arg(reinterpret_cast<quintptr>(granted.grantor))
                                        .arg(granted.svar);
                if (plan.usedLines.contains(key)) {
                    continue;
                }
                plan.usedLines.insert(key);
                if (granted.uncertain || ownAbilitiesLost || ownAbilitiesUncertain) {
                    // Whether the grant outlives a loss of abilities (CR 613.7) is not worked out here.
                    plan.manualFallback = true;
                    emitPreMoveRefusal(game, controller, card,
                                       {QStringLiteral("whether a granted enters-with-counters line applies is not "
                                                       "known"),
                                        QStringLiteral("enters with counters"), QStringLiteral("enter")},
                                       ges);
                    continue;
                }
                applySelfCounters(spec, *granted.face);
            }
        }

        // S2a2: a `DayTime$ Neither` enter line makes it day (or night) as the card enters (CR 730). `K:Daybound` is
        // the same line written as a keyword (CR 702.145a), so it is read as one more line at the end.
        rules::ReplacementSpec::EnterDayTime keywordEnter;
        const bool keywordDay = rules::ReplacementSpec::parseDayNightKeywordEnter(*face, keywordEnter);
        const int dayLines = face->replacements.size() + (keywordDay ? 1 : 0);
        for (int rIdx = 0; rIdx < dayLines; ++rIdx) {
            rules::ReplacementSpec::EnterDayTime enter;
            if (rIdx < face->replacements.size()) {
                const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*face, face->replacements.at(rIdx));
                if (spec.kind != rules::ReplacementSpec::EnterDayTimeLine || !spec.enterDayTime.present) {
                    continue;
                }
                enter = spec.enterDayTime;
            } else {
                enter = keywordEnter;
            }
            const QString dayKey = QStringLiteral("dayTime:%1:%2").arg(prof).arg(rIdx);
            if (plan.usedLines.contains(dayKey)) {
                continue;
            }
            plan.usedLines.insert(dayKey);
            if (ownAbilitiesLost) {
                continue;
            }
            if (ownAbilitiesUncertain) {
                plan.manualFallback = true;
                emitPreMoveRefusal(
                    game, controller, card,
                    {lookahead.uncertaintyReason, QStringLiteral("becomes day or night"), QStringLiteral("enter")},
                    ges);
                continue;
            }
            const Server_Game::DayTime before = game->getDayTime();
            if (before != Server_Game::DayTime::Neither) {
                continue;
            }
            game->setDayTime(enter.value == rules::ReplacementSpec::EnterDayTime::Day ? Server_Game::DayTime::Day
                                                                                      : Server_Game::DayTime::Night);
            game->noteDayTimeChanged(before, game->getDayTime(), controller->getPlayerId()); // Mode$ DayTimeChanges
            if (undoSteps) {
                ResolveUndoStep step;
                step.kind = ResolveUndoStep::DayTime;
                step.dayTimeBefore = int(before);
                undoSteps->append(step);
            }
        }

        // An enter line that makes the controller lose life as the card enters (Lich: its whole life total).
        for (int rIdx = 0; rIdx < face->replacements.size(); ++rIdx) {
            const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*face, face->replacements.at(rIdx));
            if (spec.kind != rules::ReplacementSpec::EnterLoseLifeLine || !spec.enterLoseLife.present) {
                continue;
            }
            const QString loseKey = QStringLiteral("enterLoseLife:%1:%2").arg(prof).arg(rIdx);
            if (plan.usedLines.contains(loseKey)) {
                continue;
            }
            plan.usedLines.insert(loseKey);
            if (ownAbilitiesLost) {
                continue;
            }
            if (ownAbilitiesUncertain) {
                plan.manualFallback = true;
                emitPreMoveRefusal(
                    game, controller, card,
                    {lookahead.uncertaintyReason, QStringLiteral("loses life as it enters"), QStringLiteral("enter")},
                    ges);
                continue;
            }
            const int loss =
                spec.enterLoseLife.allLife ? qMax(0, controller->getLifeTotal()) : spec.enterLoseLife.amount;
            if (loss > 0 && controller->hasLifeCounter()) {
                mutators::changeLife(controller, ges, -loss, undoSteps);
            }
        }

        // "Enters under the control of an opponent of your choice" is only honoured where the enter was planned before
        // the move (a resolving permanent spell). Server_AbstractPlayer::moveCard refuses every other card move onto a
        // battlefield and planPreMove refuses every other planned enter (tokens included), so no card reaches this
        // line unplanned. It is kept for a token made by hand (a manual create-token command), which is not moved or
        // planned and stays manual: it enters under its creator and the server only says so.
        for (int rIdx = 0; rIdx < face->replacements.size(); ++rIdx) {
            const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*face, face->replacements.at(rIdx));
            if (spec.kind != rules::ReplacementSpec::EnterUnderChosenControl) {
                continue;
            }
            const QString controlKey = enterControlKey(prof, rIdx);
            if (plan.usedLines.contains(controlKey)) {
                continue;
            }
            plan.usedLines.insert(controlKey);
            if (ownAbilitiesLost) {
                continue;
            }
            plan.manualFallback = true;
            emitPreMoveRefusal(game, controller, card,
                               {QStringLiteral("this way of entering can't put it under the chosen opponent's control"),
                                QStringLiteral("enters under an opponent's control"), QStringLiteral("enter")},
                               ges);
        }
    }

    if (plan.manualFallback) {
        card->setEtbReplacementApplied(false);
    }
    if (plan.doesntUntap && !card->getDoesntUntap()) {
        controller->setCardAttrHelper(ges, playerId, table->getName(), card->getId(), AttrDoesntUntap,
                                      QStringLiteral("1"));
        serverrules::invalidateActiveEvalCache(game);
    }
}

/// KW-RIOT: true when every branch of the enter choice puts a counter or animates (haste), not a self-Clone form.
static bool riotBranchesOnly(const rules::CardFace &face, const rules::EtbChooseSpec &spec)
{
    for (const QString &name : spec.branchSvars) {
        const QString api = rules::ScriptAbility::parse(face.svars.value(name)).api;
        if (api != QLatin1String("PutCounter") && api != QLatin1String("Animate") && api != QLatin1String("Pump")) {
            return false;
        }
    }
    return !spec.branchSvars.isEmpty();
}

bool EnterBatch::faceEntersUnderChosenControl(const rules::CardFace &face)
{
    for (const rules::ScriptAbility &line : face.replacements) {
        if (rules::cachedReplacementSpec(face, line).kind == rules::ReplacementSpec::EnterUnderChosenControl) {
            return true;
        }
    }
    return false;
}

bool EnterBatch::entersUnderChosenControl(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    const rules::CardFace *face = card ? serverrules::printedFaceOf(library, card) : nullptr;
    return face && faceEntersUnderChosenControl(*face);
}

bool EnterBatch::refuseUnhonourableHandEntry(Server_Game *game,
                                             Server_AbstractPlayer *mover,
                                             const Server_Card *card,
                                             GameEventStorage &ges)
{
    // A face-down card has no abilities (CR 708.2), so it has no such line to honour; an offered trigger is no card.
    if (!game || !card || card->getFaceDown() || card->isOfferedTrigger()) {
        return false;
    }
    // With automation off the players move cards by hand and nothing here applies.
    if (!game->getAutomateCardEffects() || !game->getRoom() || !game->getRoom()->getServer()) {
        return false;
    }
    const rules::CardScriptLibrary *libraryPtr = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!libraryPtr) {
        return false;
    }
    const rules::CardScriptLibrary &library = *libraryPtr;
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    if (face && faceEntersUnderChosenControl(*face)) {
        // No mover is never a way past the check: the card's owner is told, and if there is none it just stays.
        if (Server_AbstractPlayer *actor = mover ? mover : game->getPlayer(card->getOwnerPlayerId())) {
            emitPreMoveRefusal(game, actor, card,
                               {QStringLiteral("it stays where it is: this move can't put it under the chosen "
                                               "opponent's control, so resolve it as a spell"),
                                QStringLiteral("enters under an opponent's control"), QStringLiteral("enter")},
                               ges);
        }
        return true;
    }
    return false;
}

bool EnterBatch::refuseUnhonourableTokenEntry(Server_Game *game,
                                              Server_AbstractPlayer *creator,
                                              const Server_Card *source,
                                              const QString &name,
                                              const QString &tokenScript,
                                              GameEventStorage &ges)
{
    // With automation off the players make tokens by hand and nothing here applies.
    if (!game || !creator || !game->getAutomateCardEffects() || !game->getRoom() || !game->getRoom()->getServer()) {
        return false;
    }
    const rules::CardScriptLibrary *libraryPtr = game->getRoom()->getServer()->getCardScriptLibrary();
    if (!libraryPtr) {
        return false;
    }
    const rules::CardScriptLibrary &library = *libraryPtr;
    const rules::CardFace *face = nullptr;
    if (!tokenScript.isEmpty()) {
        if (const auto token = library.findToken(tokenScript)) {
            face = token->faces.isEmpty() ? nullptr : &token->faces[0];
        }
    } else if (const auto found = library.find(name)) {
        if (found.face >= 0 && found.face < found.script->faces.size()) {
            face = &found.script->faces[found.face];
        }
    }
    if (!face || !faceEntersUnderChosenControl(*face)) {
        return false;
    }
    gaplog::noteResolveGap(game, QStringLiteral("pick:enter-choice-manual"), name, {}, {},
                           QStringLiteral("enters under an opponent's control: a token can't be put under the "
                                          "chosen opponent's control"),
                           QStringLiteral("enter"));
    Event_GameLogNotice eventNotice;
    eventNotice.set_notice_type(Event_GameLogNotice::RESOLVE_REFUSED);
    if (source) {
        eventNotice.set_card_id(source->getId());
    }
    eventNotice.set_card_name(name.toStdString());
    eventNotice.set_zone_name(ZoneNames::TABLE);
    eventNotice.set_reason(
        QStringLiteral("create it by hand with the token's types filled in: this token can't enter under the chosen "
                       "opponent's control")
            .toStdString());
    game->enqueueRefusal(eventNotice, creator->getPlayerId(), source, ges);
    return true;
}

std::optional<QString> EnterBatch::plannedManaCost(Server_Game *game,
                                                   const rules::CardScriptLibrary &library,
                                                   const PreMoveEnterItem &item,
                                                   const EnterPlan &plan)
{
    const QString none = QStringLiteral("no cost");
    if (plan.faceDown) {
        return none; // CR 708.2a
    }
    if (plan.copyManualFallback) {
        return std::nullopt;
    }
    // A live Effect's enter-as-a-copy line is applied only when the card has moved.
    for (const serverrules::EffectReplacementSource &source : serverrules::effectReplacementSources(game, library)) {
        if (plan.usedLines.contains(QStringLiteral("effcopy:%1").arg(source.effectId))) {
            continue; // planned already: the copied profile below is what enters
        }
        for (const rules::ScriptAbility &line : source.lines) {
            const rules::ReplacementSpec &spec = rules::cachedReplacementSpec(*source.face, line);
            if (spec.kind == rules::ReplacementSpec::EffectEnterCopyLine &&
                matchQuietly(spec.effectEnterCopy.validCard,
                             serverrules::factsOf(library, item.card, item.controller == source.controller,
                                                  item.card == source.card)) != rules::Match::No) {
                return std::nullopt;
            }
        }
    }
    if (!plan.chosenCopyName.isEmpty()) {
        const rules::CardFace *copySource = findStoredCopySourceFace(library, plan);
        if (copySource && rules::EtbCopySpec::parse(*copySource).clone.setsNoManaCost) {
            return none; // "except it has no mana cost"
        }
    } else if (item.card && item.card->getCopyMods().noManaCost) {
        return none;
    }
    const rules::CardFace *face = projectedFaceOf(library, item, plan);
    if (!face) {
        return std::nullopt;
    }
    return face->manaCost.trimmed().isEmpty() ? none : face->manaCost;
}

bool EnterBatch::planPreMove(Server_Game *game,
                             const rules::CardScriptLibrary &library,
                             const QList<PreMoveEnterItem> &items,
                             const AskFn &ask,
                             QList<EnterPlan> &outPlans,
                             const QSet<const Server_Card *> &excludedFromBoard,
                             QString *errorOut,
                             const QSet<int> *alreadyUsedEffectCopies,
                             QSet<int> *usedEffectCopiesOut)
{
    outPlans.clear();
    outPlans.resize(items.size());
    QSet<int> usedEffectCopies;
    for (int i = 0; i < items.size(); ++i) {
        const PreMoveEnterItem &item = items.at(i);
        EnterPlan &plan = outPlans[i];
        plan.card = item.card;
        plan.zoneChanges = item.card ? item.card->getZoneChanges() : -1;
        plan.token = item.token;
        plan.effectTapped = item.effectTapped;
        plan.effectCounters = item.effectCounters;
        plan.initialFace = item.initialFace;
        plan.tokenScript = item.tokenScript;
        plan.displayName =
            !item.displayName.isEmpty() ? item.displayName : (item.card ? item.card->getName() : item.tokenScript);
        plan.faceDown = item.faceDown;
        if (plan.initialFace.isEmpty() && !plan.faceDown && !plan.token) {
            plan.initialFace = nightEntryFaceOf(game, library, item.card);
        }
        plan.backFaceUp = !plan.initialFace.isEmpty();
    }

    if (!game || !game->getAutomateCardEffects() || items.isEmpty()) {
        return true;
    }

    serverrules::BoardEvalScope evalScope(game, library);

    // CR 616.1: Ask starting with the active player and proceeding in turn order, and within one player in item order.
    const QList<int> seats = game->seatsFrom(game->getActivePlayer(), game->turnOrderStep());
    const auto rankOf = [&seats](const Server_Player *controller) {
        const qsizetype at = controller ? seats.indexOf(controller->getPlayerId()) : -1;
        return at < 0 ? 0 : int(at);
    };
    QList<int> order;
    order.reserve(items.size());
    for (int i = 0; i < items.size(); ++i) {
        order.append(i);
    }
    std::stable_sort(order.begin(), order.end(),
                     [&](int a, int b) { return rankOf(items.at(a).controller) < rankOf(items.at(b).controller); });

    // Exclude leaving permanents, permanents already on TABLE from this entering batch, and permanents chosen to
    // devour.
    QSet<const Server_Card *> boardExcluded = excludedFromBoard;
    for (const PreMoveEnterItem &item : items) {
        if (item.card) {
            boardExcluded.insert(item.card);
        }
    }
    QHash<int, int> lifeSpentByPlayer;

    for (const int idx : order) {
        const PreMoveEnterItem &item = items.at(idx);
        EnterPlan &plan = outPlans[idx];
        Server_Player *controller = item.controller;
        if (!controller || controller->getConceded() || plan.faceDown) {
            continue;
        }

        for (;;) {
            const rules::CardFace *face = projectedFaceOf(library, item, plan);
            if (!face || plan.manualFallback || plan.copyCount >= 16) {
                break;
            }
            plan.backFaceUp = !plan.initialFace.isEmpty();
            const QString prof = profileKey(*face, plan);
            const bool etbVetoed = rules::checkSupport(*face).etbVetoed;
            const QString cardLabel = plan.displayName.isEmpty() ? face->name : plan.displayName;
            const EnterLookahead lookahead =
                evaluateEnterLookahead(game, library, controller, item.card, face, &item, &plan, boardExcluded);

            // CR 614.12 / 616.1b: "enters under the control of an opponent of your choice" is decided first; the
            // permanent spell path puts the card on that player's battlefield (plan.enterControllerId).
            {
                bool askedControl = false;
                for (int rIdx = 0; rIdx < face->replacements.size() && !askedControl; ++rIdx) {
                    const rules::ReplacementSpec &spec =
                        rules::cachedReplacementSpec(*face, face->replacements.at(rIdx));
                    if (spec.kind != rules::ReplacementSpec::EnterUnderChosenControl) {
                        continue;
                    }
                    const QString controlKey = enterControlKey(prof, rIdx);
                    if (plan.usedLines.contains(controlKey)) {
                        continue;
                    }
                    plan.usedLines.insert(controlKey);
                    if (lookahead.losesOwnEtbAbilities()) {
                        // The line is certainly lost (Humility-style): the card enters under its caster as any
                        // other permanent would, which is the rules-correct result, so nothing is asked or refused.
                        continue;
                    }
                    if (!item.honoursEnterControl) {
                        // Refused before anything moves: this route would put the card on the wrong battlefield.
                        gaplog::noteResolveGap(game, QStringLiteral("refused:enter-under-chosen-control"), cardLabel,
                                               {}, QStringLiteral("Moved"), QStringLiteral("EnterUnderChosenControl"),
                                               QStringLiteral("enter"));
                        if (errorOut) {
                            *errorOut = QStringLiteral("%1 enters under an opponent's control of its caster's choice; "
                                                       "resolve it as a spell, or enter it by hand")
                                            .arg(cardLabel);
                        }
                        return false;
                    }
                    if (lookahead.abilityLossUncertain()) {
                        // The server can't tell whether the line still applies: never enter under the wrong player.
                        gaplog::noteResolveGap(game, QStringLiteral("refused:enter-under-chosen-control"), cardLabel,
                                               {}, QStringLiteral("Moved"), QStringLiteral("EnterUnderChosenControl"),
                                               QStringLiteral("enter"));
                        if (errorOut) {
                            *errorOut = QStringLiteral("%1 enters under an opponent's control of its caster's choice, "
                                                       "and the server can't tell whether that still applies (%2)")
                                            .arg(cardLabel, lookahead.uncertaintyReason);
                        }
                        return false;
                    }
                    QList<int> options;
                    for (Server_Player *p : serverrules::livePlayers(game)) {
                        if (p != controller) {
                            options.append(p->getPlayerId());
                        }
                    }
                    if (options.isEmpty()) {
                        gaplog::noteResolveGap(game, QStringLiteral("refused:enter-under-chosen-control"), cardLabel,
                                               {}, QStringLiteral("Moved"), QStringLiteral("EnterUnderChosenControl"),
                                               QStringLiteral("enter"));
                        if (errorOut) {
                            *errorOut = QStringLiteral("%1 enters under an opponent's control of its caster's choice, "
                                                       "and there is no opponent to choose")
                                            .arg(cardLabel);
                        }
                        return false;
                    }
                    if (options.size() == 1) {
                        plan.enterControllerId = options.first();
                    } else {
                        PromptSpec pspec;
                        pspec.kind = PromptSpec::PickPlayer;
                        pspec.responderId = controller->getPlayerId();
                        pspec.min = 1;
                        pspec.max = 1;
                        pspec.text = QStringLiteral("Choose an opponent to give control of %1 to").arg(cardLabel);
                        for (int id : options) {
                            if (auto *p = qobject_cast<Server_Player *>(game->getPlayers().value(id))) {
                                pspec.options.append({QStringLiteral("p%1").arg(id),
                                                      QString::fromStdString(p->getUserInfo()->name()), id});
                            }
                        }
                        QStringList keys;
                        if (!ask(pspec, keys)) {
                            plan.usedLines.remove(controlKey);
                            return false;
                        }
                        const int chosenId =
                            keys.value(0).startsWith(QLatin1Char('p')) ? keys.value(0).mid(1).toInt() : -1;
                        if (!options.contains(chosenId)) {
                            plan.usedLines.remove(controlKey);
                            if (errorOut) {
                                *errorOut = QStringLiteral("the choice is no longer on offer");
                            }
                            return false;
                        }
                        plan.enterControllerId = chosenId;
                    }
                    askedControl = true;
                }
                if (plan.manualFallback) {
                    break;
                }
                if (askedControl) {
                    continue; // re-evaluate the profile with the choice made
                }
            }

            // CR 614.12 / 616.1c: an Effect's "it enters as a copy of <the chosen creature>" (Mystic Reflection) is
            // that copy's enter event, so choose it here and plan the rest against the copied profile.
            {
                const EffectEnterCopyOutcome outcome = [&]() {
                    for (const serverrules::EffectReplacementSource &source :
                         serverrules::effectReplacementSources(game, library)) {
                        const QString key = QStringLiteral("effcopy:%1").arg(source.effectId);
                        if (plan.usedLines.contains(key)) {
                            continue;
                        }
                        if (alreadyUsedEffectCopies && alreadyUsedEffectCopies->contains(source.effectId)) {
                            // An earlier enter batch of this resolve already used the one-shot Effect up. Note the
                            // line as used here too, so plannedManaCost reads the uncopied card.
                            plan.usedLines.insert(key);
                            continue;
                        }
                        const rules::CardFacts facts = projectedFactsOf(
                            library, item, plan, face, controller == source.controller, item.card == source.card);
                        EffectEnterCopyOutcome found = effectEnterCopyForSource(game, library, face, source, facts);
                        if (found.kind != EffectEnterCopyOutcome::Kind::None) {
                            return found;
                        }
                    }
                    return EffectEnterCopyOutcome{};
                }();
                if (outcome.kind != EffectEnterCopyOutcome::Kind::None) {
                    // The event uses the Effect up whether the copy is applied or left to the players (CR 614.5).
                    plan.usedLines.insert(outcome.key);
                    if (!plan.effectCopyRetireIds.contains(outcome.effectId)) {
                        plan.effectCopyRetireIds.append(outcome.effectId);
                    }
                    usedEffectCopies.insert(outcome.effectId);
                    if (outcome.kind == EffectEnterCopyOutcome::Kind::Refused) {
                        plan.manualFallback = true;
                        plan.copyManualFallback = true;
                        plan.deferredNotices.append(
                            {outcome.reason, QStringLiteral("enters as a copy"), QStringLiteral("enter-copy")});
                        break;
                    }
                    plan.chosenCopyName = outcome.copiedName;
                    plan.copySourceCard.clear();
                    plan.copySourceFace.clear();
                    ++plan.copyCount;
                    plan.tapDecided = false;
                    continue;
                }
            }

            // CR 616.1c: Copy precedes other ETB replacements and restarts the profile loop (CR 616.1f).
            const QString copyKey = QStringLiteral("copy:%1").arg(prof);
            if (!plan.usedLines.contains(copyKey)) {
                const rules::EtbCopySpec spec = rules::EtbCopySpec::parse(*face);
                std::optional<int> gateValue = 1;
                if (spec.present && !etbVetoed) {
                    if (lookahead.losesOwnEtbAbilities()) {
                        plan.usedLines.insert(copyKey);
                    } else if (lookahead.abilityLossUncertain()) {
                        plan.usedLines.insert(copyKey);
                        plan.manualFallback = true;
                        plan.copyManualFallback = true;
                        plan.deferredNotices.append({lookahead.uncertaintyReason, QStringLiteral("enters as a copy"),
                                                     QStringLiteral("enter-copy")});
                        break;
                    } else if (!spec.isReadable()) {
                        plan.usedLines.insert(copyKey);
                        plan.manualFallback = true;
                        plan.copyManualFallback = true;
                        plan.deferredNotices.append({spec.unsupported.join(QStringLiteral(", ")),
                                                     QStringLiteral("enters as a copy"), QStringLiteral("enter-copy")});
                        break;
                    } else if (!spec.checkSvar.isEmpty() &&
                               !(gateValue = evaluateEtbCopyGate(game, library, controller, item.card, *face, spec))) {
                        plan.usedLines.insert(copyKey);
                        plan.manualFallback = true;
                        plan.copyManualFallback = true;
                        plan.deferredNotices.append(
                            {QStringLiteral("the server can't tell whether the copy condition holds"),
                             QStringLiteral("enters as a copy"), QStringLiteral("enter-copy")});
                        break;
                    } else if (*gateValue <= 0) {
                        // T5B: the CountExpr the line's CheckSVar$ names does not hold: no question this time.
                    } else {
                        bool blocked = false;
                        const QList<Server_Card *> candidates =
                            preMoveCopyCandidates(game, library, spec, controller, item.card, boardExcluded, blocked);
                        const bool grave = spec.clone.choiceZone == QLatin1String("Graveyard");
                        if (candidates.isEmpty()) {
                            plan.usedLines.insert(copyKey);
                            if (blocked) {
                                plan.manualFallback = true;
                                plan.copyManualFallback = true;
                                plan.deferredNotices.append(
                                    {grave ? QStringLiteral("the server can't copy what is in a graveyard")
                                           : QStringLiteral("the server can't copy what is on the battlefield"),
                                     QStringLiteral("enters as a copy"), QStringLiteral("enter-copy")});
                                break;
                            }
                        } else {
                            PromptSpec pspec;
                            pspec.kind = PromptSpec::PickCards;
                            pspec.responderId = controller->getPlayerId();
                            pspec.min = spec.optional ? 0 : 1;
                            pspec.max = 1;
                            pspec.text =
                                grave
                                    ? QStringLiteral("Choose a card in a graveyard for %1 to enter as a copy of")
                                          .arg(cardLabel)
                                    : QStringLiteral("Choose a permanent for %1 to enter as a copy of").arg(cardLabel);
                            for (const Server_Card *candidate : candidates) {
                                PromptOption o;
                                o.key = preMoveCardKey(candidate);
                                o.label = candidate->getName();
                                o.playerId = candidate->getZone()->getPlayer()->getPlayerId();
                                o.zoneName = candidate->getZone()->getName();
                                o.cardId = candidate->getId();
                                pspec.options.append(o);
                            }
                            QStringList keys;
                            if (!ask(pspec, keys)) {
                                return false;
                            }
                            plan.usedLines.insert(copyKey);
                            if (!keys.isEmpty()) {
                                Server_Card *chosen = nullptr;
                                for (Server_Card *candidate : candidates) {
                                    if (preMoveCardKey(candidate) == keys.first()) {
                                        chosen = candidate;
                                        break;
                                    }
                                }
                                if (!chosen) {
                                    if (errorOut) {
                                        *errorOut = QStringLiteral("the chosen permanent can no longer be copied");
                                    }
                                    return false;
                                }
                                const rules::CardFace *chosenFace = serverrules::printedFaceOf(library, chosen);
                                plan.copySourceCard = !plan.chosenCopyName.isEmpty()
                                                          ? plan.chosenCopyName
                                                          : (item.card ? item.card->getName() : plan.tokenScript);
                                const bool hasCopiedOrFace =
                                    !chosen->getCopyOf().isEmpty() || !chosen->getActiveFace().isEmpty();
                                plan.chosenCopyName =
                                    (hasCopiedOrFace && chosenFace && library.find(chosenFace->name))
                                        ? chosenFace->name
                                        : (!chosen->getCopyOf().isEmpty() ? chosen->getCopyOf() : chosen->getName());
                                plan.copySourceFace = face->name;
                                ++plan.copyCount;
                                plan.tapDecided = false;
                                if (spec.clone.intoPlayTapped) {
                                    plan.effectTapped = true;
                                }
                                continue;
                            }
                        }
                    }
                }
                plan.usedLines.insert(copyKey);
            }

            // CR 616.1e: "As ~ enters, choose color / type" precedes Devour and counters.
            const QString chooseKey = QStringLiteral("choose:%1").arg(prof);
            if (!plan.usedLines.contains(chooseKey)) {
                const rules::EtbChooseSpec spec = rules::EtbChooseSpec::parse(*face);
                if (spec.present) {
                    if (lookahead.losesOwnEtbAbilities() || !choiceMayApply(spec, lookahead.facts)) {
                        plan.usedLines.insert(chooseKey);
                    } else if (lookahead.abilityLossUncertain()) {
                        plan.usedLines.insert(chooseKey);
                        plan.manualFallback = true;
                        plan.deferredNotices.append({spec.refusalReason(cardLabel, lookahead.uncertaintyReason),
                                                     QStringLiteral("enters with a choice"),
                                                     QStringLiteral("enter-copy")});
                        break;
                    } else if (etbVetoed || (!spec.coinFlip && spec.sacrificeAll.isEmpty() && !spec.isReadable())) {
                        plan.usedLines.insert(chooseKey);
                        plan.manualFallback = true;
                        plan.deferredNotices.append(
                            {spec.refusalReason(cardLabel, etbVetoed ? kVetoedChoice : QString()),
                             QStringLiteral("enters with a choice"), QStringLiteral("enter-copy")});
                        break;
                    } else if (spec.coinFlip) {
                        // Asks nothing: the coin is flipped once the card is there.
                        plan.coinFlipPending = true;
                    } else if (!spec.sacrificeAll.isEmpty()) {
                        plan.sacrificeAllPending = true;
                    } else if (!spec.branchSvars.isEmpty() && riotBranchesOnly(*face, spec)) {
                        // KW-RIOT: a counter or haste, asked like the Command_MoveCard enter prompt.
                        PromptSpec pspec;
                        pspec.kind = PromptSpec::PickMode;
                        pspec.responderId = controller->getPlayerId();
                        QStringList paidKeys;
                        bool paidKeysRead = false;
                        if (spec.opponentChooses()) {
                            // KW-TRIBUTE: the one opponent answers; with several, the controller picks which.
                            QList<Server_Player *> opponents;
                            for (Server_Player *p : serverrules::livePlayers(game)) {
                                if (p != controller) {
                                    opponents.append(p);
                                }
                            }
                            if (opponents.isEmpty()) {
                                plan.usedLines.insert(chooseKey);
                                plan.manualFallback = true;
                                plan.deferredNotices.append({QStringLiteral("there is no opponent to choose"),
                                                             QStringLiteral("enters with a choice"),
                                                             QStringLiteral("enter-copy")});
                                break;
                            }
                            int opponentId = opponents.first()->getPlayerId();
                            if (opponents.size() > 1) {
                                PromptSpec who;
                                who.kind = PromptSpec::PickPlayer;
                                who.responderId = controller->getPlayerId();
                                who.min = 1;
                                who.max = 1;
                                who.text =
                                    QStringLiteral("Choose which opponent decides tribute for %1").arg(cardLabel);
                                for (Server_Player *p : opponents) {
                                    who.options.append({QStringLiteral("p%1").arg(p->getPlayerId()),
                                                        QString::fromStdString(p->getUserInfo()->name()),
                                                        p->getPlayerId()});
                                }
                                QStringList whoKeys;
                                if (!ask(who, whoKeys)) {
                                    return false;
                                }
                                opponentId = -1;
                                for (Server_Player *p : opponents) {
                                    if (whoKeys.value(0) == QStringLiteral("p%1").arg(p->getPlayerId())) {
                                        opponentId = p->getPlayerId();
                                    }
                                }
                                if (opponentId < 0) {
                                    if (errorOut) {
                                        *errorOut = QStringLiteral("the choice is no longer on offer");
                                    }
                                    return false;
                                }
                            }
                            pspec.responderId = opponentId;
                            // Re-planning after an unchosen opponent left: the recorded "which opponent" answer is
                            // still the next stored answer, so take it before the pay-or-not question (or the cursor
                            // desyncs).
                            if (opponents.size() == 1) {
                                PromptSpec lone;
                                lone.kind = PromptSpec::PickPlayer;
                                lone.responderId = controller->getPlayerId();
                                lone.min = 1;
                                lone.max = 1;
                                lone.noPromptIfUnanswered = true;
                                lone.options.append({QStringLiteral("p%1").arg(opponentId),
                                                     QString::fromStdString(opponents.first()->getUserInfo()->name()),
                                                     opponentId});
                                for (const QString &name : spec.branchSvars) {
                                    lone.options.append({name, name});
                                }
                                QStringList loneKeys;
                                if (!ask(lone, loneKeys)) {
                                    return false;
                                }
                                if (loneKeys.size() == 1 && spec.branchSvars.contains(loneKeys.first())) {
                                    paidKeys = loneKeys; // it was the pay-or-not answer itself
                                    paidKeysRead = true;
                                }
                            }
                        }
                        pspec.min = 1;
                        pspec.max = 1;
                        pspec.text = spec.opponentChooses() ? QStringLiteral("Pay tribute for %1?").arg(cardLabel)
                                                            : QStringLiteral("Choose what %1 enters as").arg(cardLabel);
                        for (const QString &name : spec.branchSvars) {
                            const rules::ScriptAbility branch = rules::ScriptAbility::parse(face->svars.value(name));
                            pspec.options.append({name, branch.param(QStringLiteral("SpellDescription"), name)});
                        }
                        QStringList keys = paidKeys;
                        if (!paidKeysRead && !ask(pspec, keys)) {
                            return false;
                        }
                        if (keys.size() != 1 || !spec.branchSvars.contains(keys.first())) {
                            if (errorOut) {
                                *errorOut = QStringLiteral("the choice is no longer on offer");
                            }
                            return false;
                        }
                        plan.chosenBranch = keys.first();
                    } else {
                        if (spec.playerChoice) {
                            QList<int> live;
                            for (Server_Player *p : serverrules::livePlayers(game)) {
                                live.append(p->getPlayerId());
                            }
                            const QList<int> options = spec.choosablePlayerIds(live, controller->getPlayerId());
                            if (options.isEmpty()) {
                                plan.usedLines.insert(chooseKey);
                                plan.manualFallback = true;
                                plan.deferredNotices.append({QStringLiteral("there is no player to choose"),
                                                             QStringLiteral("enters with a choice"),
                                                             QStringLiteral("enter-copy")});
                                break;
                            }
                            if (options.size() == 1) {
                                plan.chosenPlayerId = options.first();
                            } else {
                                PromptSpec pspec;
                                pspec.kind = PromptSpec::PickPlayer;
                                pspec.responderId = controller->getPlayerId();
                                pspec.min = 1;
                                pspec.max = 1;
                                pspec.text = QStringLiteral("Choose a player for %1").arg(cardLabel);
                                for (int id : options) {
                                    if (auto *p = qobject_cast<Server_Player *>(game->getPlayers().value(id))) {
                                        pspec.options.append({QStringLiteral("p%1").arg(id),
                                                              QString::fromStdString(p->getUserInfo()->name()), id});
                                    }
                                }
                                QStringList keys;
                                if (!ask(pspec, keys)) {
                                    return false;
                                }
                                const int chosenId =
                                    keys.value(0).startsWith(QLatin1Char('p')) ? keys.value(0).mid(1).toInt() : -1;
                                if (!options.contains(chosenId)) {
                                    if (errorOut) {
                                        *errorOut = QStringLiteral("the choice is no longer on offer");
                                    }
                                    return false;
                                }
                                plan.chosenPlayerId = chosenId;
                            }
                            plan.usedLines.insert(chooseKey);
                            continue;
                        }
                        if (spec.evenOddChoice) {
                            QStringList keys;
                            if (!ask(effecthandlers::enterEvenOddPrompt(controller->getPlayerId(), cardLabel), keys)) {
                                return false;
                            }
                            if (keys.value(0) != QLatin1String("Odd") && keys.value(0) != QLatin1String("Even")) {
                                if (errorOut) {
                                    *errorOut = QStringLiteral("the choice is no longer on offer");
                                }
                                return false;
                            }
                            plan.chosenParity = keys.value(0);
                            plan.usedLines.insert(chooseKey);
                            continue;
                        }
                        if (spec.directionChoice) {
                            QStringList keys;
                            if (!ask(effecthandlers::enterDirectionPrompt(controller->getPlayerId(), cardLabel),
                                     keys)) {
                                return false;
                            }
                            if (keys.value(0) != QLatin1String("Left") && keys.value(0) != QLatin1String("Right")) {
                                if (errorOut) {
                                    *errorOut = QStringLiteral("the choice is no longer on offer");
                                }
                                return false;
                            }
                            plan.chosenParity = keys.value(0);
                            plan.usedLines.insert(chooseKey);
                            continue;
                        }
                        if (!spec.modeSvars.isEmpty()) {
                            QStringList keys;
                            if (!ask(effecthandlers::enterModePrompt(spec, *face, controller->getPlayerId(), cardLabel),
                                     keys)) {
                                return false;
                            }
                            if (keys.size() != 1 || !spec.modeSvars.contains(keys.first())) {
                                if (errorOut) {
                                    *errorOut = QStringLiteral("the choice is no longer on offer");
                                }
                                return false;
                            }
                            plan.chosenMode = keys.first();
                            plan.usedLines.insert(chooseKey);
                            continue;
                        }
                        if (spec.numberChoice) {
                            rules::EtbChooseSpec asked = spec;
                            if (spec.payLife) {
                                const std::optional<int> ceiling =
                                    asEntersLifeCeiling(game, library, controller, item.card, *face, spec);
                                if (!ceiling) {
                                    plan.usedLines.insert(chooseKey);
                                    plan.manualFallback = true;
                                    plan.deferredNotices.append(
                                        {QStringLiteral("the life that may be paid can't be read"),
                                         QStringLiteral("enters with a choice"), QStringLiteral("enter-copy")});
                                    break;
                                }
                                // Life another entry of this batch already pays is gone.
                                asked.number.max =
                                    qBound(0,
                                           serverrules::payableLife(controller, rules::LifePayment::NotACost) -
                                               lifeSpentByPlayer.value(controller->getPlayerId()),
                                           *ceiling);
                                asked.number.unbounded = asked.number.max > 0;
                            }
                            int value = asked.number.min;
                            if (asked.number.random) {
                                // Drawn once: the plan is rebuilt after each later answer and keeps the first draw.
                                // The plan is rebuilt after each later answer, so the draw is kept on the card.
                                if (item.card && item.card->getPendingEnterDraw()) {
                                    value = *item.card->getPendingEnterDraw();
                                } else {
                                    value = static_cast<int>(rng->rand(asked.number.min, asked.number.max));
                                    if (item.card) {
                                        item.card->setPendingEnterDraw(value);
                                    }
                                }
                            } else if (asked.number.unbounded || asked.number.min != asked.number.max) {
                                const PromptSpec pspec =
                                    effecthandlers::enterNumberPrompt(asked, controller->getPlayerId(), cardLabel);
                                QStringList keys;
                                if (!ask(pspec, keys)) {
                                    return false;
                                }
                                bool numeric = false;
                                value = keys.value(0).toInt(&numeric);
                                if (!numeric || value < asked.number.min || value > asked.number.max) {
                                    if (errorOut) {
                                        *errorOut = QStringLiteral("the choice is no longer on offer");
                                    }
                                    return false;
                                }
                            }
                            if (spec.payLife) {
                                plan.payLifeTotal += value;
                                lifeSpentByPlayer[controller->getPlayerId()] += value;
                            }
                            plan.chosenNumber = value;
                            plan.chosenNumberSecret = spec.secretNumber;
                            plan.usedLines.insert(chooseKey);
                            continue;
                        }
                        if (spec.exileChoice) {
                            std::optional<QList<Server_Card *>> candidates =
                                enterExileCandidates(library, spec, controller);
                            if (!candidates) {
                                plan.usedLines.insert(chooseKey);
                                plan.manualFallback = true;
                                plan.deferredNotices.append(
                                    {QStringLiteral("the server can't tell which cards can be exiled"),
                                     QStringLiteral("enters with a choice"), QStringLiteral("enter-copy")});
                                break;
                            }
                            // A card another entry of this batch already takes is no longer on offer.
                            for (const EnterPlan &other : outPlans) {
                                candidates->removeAll(qobject_cast<Server_Card *>(other.exileChosen.data()));
                            }
                            Server_Card *chosen = candidates->value(0, nullptr);
                            if (candidates->size() > 1) {
                                PromptSpec pspec;
                                pspec.kind = PromptSpec::PickCards;
                                pspec.responderId = controller->getPlayerId();
                                pspec.min = 1;
                                pspec.max = 1;
                                pspec.text = QStringLiteral("Choose a card to exile as %1 enters").arg(cardLabel);
                                for (Server_Card *each : *candidates) {
                                    pspec.options.append({effectsupport::cardOptionKey(each),
                                                          effecthandlers::nameOf(each), each->getId()});
                                }
                                QStringList keys;
                                if (!ask(pspec, keys)) {
                                    return false;
                                }
                                chosen = nullptr;
                                for (Server_Card *each : *candidates) {
                                    if (effectsupport::cardOptionKey(each) == keys.value(0)) {
                                        chosen = each;
                                    }
                                }
                                if (!chosen) {
                                    if (errorOut) {
                                        *errorOut = QStringLiteral("the choice is no longer on offer");
                                    }
                                    return false;
                                }
                            }
                            plan.exileAsItEnters = true;
                            plan.exileChosen = chosen;
                            plan.exileChosenZoneChanges = chosen ? chosen->getZoneChanges() : -1;
                            plan.usedLines.insert(chooseKey);
                            continue;
                        }
                        const QStringList creatureTypes = library.creatureTypes();
                        const QStringList landTypes = library.landTypes();
                        const rules::ChooseSpec choose =
                            rules::ChooseSpec::parse(spec.link, &creatureTypes, nullptr, &landTypes);
                        if (!choose.reasons.isEmpty()) {
                            plan.usedLines.insert(chooseKey);
                            plan.manualFallback = true;
                            plan.deferredNotices.append({choose.reasons.join(QStringLiteral(", ")),
                                                         QStringLiteral("enters with a choice"),
                                                         QStringLiteral("enter-copy")});
                            break;
                        }
                        const bool isColor = choose.kind == rules::ChooseSpec::Color;
                        const bool isName = choose.kind == rules::ChooseSpec::Name;
                        if (choose.options.size() == 1) {
                            if (isName) {
                                plan.chosenName = choose.options.first();
                            } else {
                                plan.chosenValues.append({isColor, choose.options.first()});
                            }
                        } else {
                            PromptSpec pspec;
                            pspec.kind = choose.open ? PromptSpec::PickText : PromptSpec::PickMode;
                            if (choose.open) {
                                pspec.nameFilter = choose.validCards;
                            }
                            pspec.responderId = controller->getPlayerId();
                            pspec.min = 1;
                            pspec.max = 1;
                            pspec.text = isName    ? QStringLiteral("Choose a card name for %1").arg(cardLabel)
                                         : isColor ? QStringLiteral("Choose a color for %1").arg(cardLabel)
                                                   : QStringLiteral("Choose a type for %1").arg(cardLabel);
                            if (choose.open) {
                                if (!choose.promptText.isEmpty()) {
                                    pspec.text = choose.promptText;
                                } else if (!choose.validDescription.isEmpty()) {
                                    pspec.text += QStringLiteral(" (%1)").arg(choose.validDescription);
                                }
                            }
                            for (const QString &opt : choose.options) {
                                pspec.options.append({opt, opt});
                            }
                            QStringList keys;
                            if (!ask(pspec, keys)) {
                                return false;
                            }
                            const bool answerOk =
                                !keys.isEmpty() &&
                                (choose.open
                                     ? rules::resolveTypedCardName(library, keys.first(), choose.validCards).status ==
                                           rules::NamedCardResult::Ok
                                     : choose.options.contains(keys.first()));
                            if (!answerOk) {
                                if (errorOut) {
                                    *errorOut = QStringLiteral("the choice is no longer on offer");
                                }
                                return false;
                            }
                            if (isName) {
                                plan.chosenName = keys.first();
                            } else {
                                plan.chosenValues.append({isColor, keys.first()});
                            }
                        }
                    }
                }
                plan.usedLines.insert(chooseKey);
            }

            // CR 616.1e: Devour sacrifices and counters.
            const QString devourKey = QStringLiteral("devour:%1").arg(prof);
            if (!plan.usedLines.contains(devourKey)) {
                const rules::EtbDevour devour = rules::EtbDevour::parseFace(*face);
                const QString devourUnreadable = devour.unsupported.join(QStringLiteral(", "));
                const bool devourSeveral = devour.unsupported.contains(QStringLiteral("etbdevour:several"));
                const QString devourWhat = devour.reveal ? QStringLiteral("amplifies") : QStringLiteral("devours");
                if ((devour.isValid() || !devourUnreadable.isEmpty()) && !etbVetoed) {
                    if (lookahead.losesOwnEtbAbilities()) {
                        plan.usedLines.insert(devourKey);
                    } else if (lookahead.abilityLossUncertain()) {
                        plan.usedLines.insert(devourKey);
                        plan.manualFallback = true;
                        plan.deferredNotices.append(
                            {lookahead.uncertaintyReason, devourWhat, QStringLiteral("enter-copy")});
                        break;
                    } else if (!devour.isValid() || devourSeveral) {
                        plan.usedLines.insert(devourKey);
                        plan.manualFallback = true;
                        plan.deferredNotices.append(
                            {devourSeveral ? QStringLiteral("more than one Devour keyword") : devourUnreadable,
                             devourWhat, QStringLiteral("enter-copy")});
                        break;
                    } else if (devour.reveal && lookahead.typesUncertain) {
                        plan.usedLines.insert(devourKey);
                        plan.manualFallback = true;
                        plan.deferredNotices.append({QStringLiteral("its creature types are not known"), devourWhat,
                                                     QStringLiteral("enter-copy")});
                        break;
                    } else {
                        // boardExcluded holds every card of this batch: one that enters too can't be revealed.
                        const QList<Server_Card *> candidates =
                            devour.reveal ? handCardsToReveal(library, devour.selector, controller, lookahead.facts,
                                                              boardExcluded)
                                          : preMoveDevourCandidates(library, devour, controller, boardExcluded);
                        if (!candidates.isEmpty()) {
                            PromptSpec pspec;
                            pspec.kind = PromptSpec::PickCards;
                            pspec.responderId = controller->getPlayerId();
                            pspec.min = 0;
                            pspec.max = candidates.size();
                            pspec.hidesAmounts = devour.reveal; // how many hand cards match is hidden information
                            pspec.text =
                                devour.reveal
                                    ? QStringLiteral("Reveal any number of cards from your hand that share a creature "
                                                     "type with %1 (%2 +1/+1 counter(s) each)")
                                          .arg(cardLabel)
                                          .arg(devour.perCreature)
                                    : QStringLiteral("Sacrifice any number of permanents to devour %1 for %2 (%3 "
                                                     "+1/+1 counter(s) each)")
                                          .arg(devour.perCreature)
                                          .arg(cardLabel)
                                          .arg(devour.perCreature);
                            for (const Server_Card *candidate : candidates) {
                                PromptOption o;
                                o.key = preMoveCardKey(candidate);
                                o.label = candidate->getName();
                                o.playerId = controller->getPlayerId();
                                o.zoneName = devour.reveal ? ZoneNames::HAND : ZoneNames::TABLE;
                                o.cardId = candidate->getId();
                                pspec.options.append(o);
                            }
                            QStringList keys;
                            if (!ask(pspec, keys)) {
                                return false;
                            }
                            EnterPlan::DevourChoice choice;
                            choice.reveal = devour.reveal;
                            choice.perCreature = devour.perCreature;
                            for (const QString &key : keys) {
                                Server_Card *match = nullptr;
                                for (Server_Card *candidate : candidates) {
                                    if (preMoveCardKey(candidate) == key) {
                                        match = candidate;
                                        break;
                                    }
                                }
                                if (!match) {
                                    if (errorOut) {
                                        *errorOut =
                                            devour.reveal
                                                ? QStringLiteral("a chosen card can no longer be revealed")
                                                : QStringLiteral("a chosen permanent can no longer be sacrificed");
                                    }
                                    return false;
                                }
                                choice.targets.append(match);
                                if (!devour.reveal) { // a revealed card stays: another entering card may reveal it too
                                    boardExcluded.insert(match);
                                }
                            }
                            // An empty answer is still recorded: the permanent devoured nothing.
                            plan.devourChoices.append(choice);
                            if (!choice.targets.isEmpty()) {
                                plan.effectCounters[QStringLiteral("+1/+1")] +=
                                    choice.targets.size() * choice.perCreature;
                            }
                        } else {
                            // Nothing to devour: still an answer ("devoured nothing"), not an unrecorded devour.
                            EnterPlan::DevourChoice choice;
                            choice.perCreature = devour.perCreature;
                            plan.devourChoices.append(choice);
                        }
                    }
                }
                plan.usedLines.insert(devourKey);
            }

            break;
        }
    }

    for (const int idx : order) {
        const PreMoveEnterItem &item = items.at(idx);
        EnterPlan &plan = outPlans[idx];
        Server_Player *controller = item.controller;
        if (!controller || controller->getConceded() || plan.faceDown) {
            continue;
        }
        if (plan.copyManualFallback) {
            plan.finalTapped = plan.effectTapped;
            plan.tapDecided = true;
            continue;
        }
        if (const rules::CardFace *face = projectedFaceOf(library, item, plan)) {
            if (!evaluatePreMoveTapAndUntap(game, library, item, *face, ask, boardExcluded, lifeSpentByPlayer, plan,
                                            errorOut)) {
                return false;
            }
        }
    }

    if (usedEffectCopiesOut) {
        usedEffectCopiesOut->unite(usedEffectCopies);
    }
    return true;
}

void EnterBatch::commitPreMove(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const QList<Server_Card *> &committedCards,
                               const QList<Server_Player *> &controllers,
                               QList<EnterPlan> &plans,
                               GameEventStorage &ges,
                               QList<ResolveUndoStep> &undoSteps,
                               ResolveRecord *recordOut)
{
    if (!game) {
        return;
    }

    QSet<const Server_Card *> enteringSet;
    QList<QPair<QPointer<Server_ArrowTarget>, int>> batchMembers;
    const int count = qMin(committedCards.size(), qMin(controllers.size(), plans.size()));
    for (int i = 0; i < count; ++i) {
        Server_Card *card = committedCards.at(i);
        Server_Player *controller = controllers.at(i);
        Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
        if (card && controller && table && !controller->getConceded() && table->getCards().contains(card)) {
            enteringSet.insert(card);
            batchMembers.append({QPointer<Server_ArrowTarget>(card), card->getZoneChanges()});
        }
    }
    if (enteringSet.isEmpty()) {
        return;
    }

    for (TriggerEvent &ev : game->pendingTriggerEvents) {
        if (ev.kind == rules::TriggerSpec::Event::Entered &&
            enteringSet.contains(qobject_cast<const Server_Card *>(ev.subject.data()))) {
            ev.enterReplaced = true;
        }
    }

    QList<const Server_Card *> tokensToRefresh;
    QList<int> effectsToRetire;
    for (int i = 0; i < count; ++i) {
        Server_Card *card = committedCards.at(i);
        Server_Player *controller = controllers.at(i);
        Server_CardZone *table = controller ? controller->getZones().value(ZoneNames::TABLE) : nullptr;
        if (!card || !enteringSet.contains(card) || !table) {
            continue;
        }
        EnterPlan &plan = plans[i];
        plan.card = card;
        plan.zoneChanges = card->getZoneChanges();
        card->setEnteredWith(batchMembers);

        if (card->getFaceDown() || card->isOfferedTrigger()) {
            continue;
        }

        if (!plan.etbResetDone) {
            card->resetOnEnterBattlefield();
            plan.etbResetDone = true;
        }

        if (!game->getAutomateCardEffects()) {
            continue;
        }

        for (const EnterPlan::DeferredNotice &notice : plan.deferredNotices) {
            emitPreMoveRefusal(game, controller, card, notice, ges);
        }
        if (plan.deferUntappedGap) {
            recordUntappedGap(game, card, plan);
        }

        if (plan.payLifeTotal > 0 && controller->hasLifeCounter()) {
            mutators::changeLife(controller, ges, -plan.payLifeTotal, &undoSteps);
        }

        // Shows everyone those of @p cards that are still in the controller's hand; returns how many.
        const auto revealFromHand = [&](const QList<QPointer<QObject>> &cards) {
            Server_CardZone *hand = controller->getZones().value(ZoneNames::HAND);
            QList<Server_Card *> toShow;
            QList<int> ids;
            for (const QPointer<QObject> &ptr : cards) {
                if (auto *rc = qobject_cast<Server_Card *>(ptr.data()); hand && rc && hand->getCards().contains(rc)) {
                    toShow.append(rc);
                    ids.append(rc->getId());
                }
            }
            if (!toShow.isEmpty()) {
                controller->revealCards(hand, toShow, ids, false, -1, false, ges);
            }
            return int(toShow.size());
        };
        revealFromHand(plan.revealCards);

        // One-shot Effect enter-as-a-copy lines chosen while planning retire once after the whole batch: every
        // matching card of one event is copied.
        for (int effectId : plan.effectCopyRetireIds) {
            if (!effectsToRetire.contains(effectId)) {
                effectsToRetire.append(effectId);
            }
        }
        plan.effectCopyRetireIds.clear();

        if (!plan.chosenCopyName.isEmpty()) {
            rules::EtbCopySpec copySpec;
            const rules::CopySpec *exceptions = nullptr;
            if (!plan.copySourceFace.isEmpty()) {
                if (const rules::CardFace *copySrc = findStoredCopySourceFace(library, plan)) {
                    copySpec = rules::EtbCopySpec::parse(*copySrc);
                    if (copySpec.present && copySpec.isReadable()) {
                        exceptions = &copySpec.clone;
                    }
                }
            }
            effecthandlers::applyCloneCopy(card, controller, plan.chosenCopyName, ges, undoSteps, exceptions);
        }

        for (const auto &[isColor, val] : plan.chosenValues) {
            effecthandlers::applyChoice(card, controller, isColor, val, ges, undoSteps);
        }
        if (!plan.chosenName.isEmpty()) {
            effecthandlers::applyCardName(card, controller, plan.chosenName, ges, undoSteps);
        }
        if (!plan.chosenParity.isEmpty()) {
            effecthandlers::applyChosenParity(card, controller, plan.chosenParity, ges, undoSteps);
        }
        if (!plan.chosenMode.isEmpty()) {
            effecthandlers::applyChosenMode(card, controller, plan.chosenMode, ges, undoSteps);
        }
        card->setPendingEnterDraw(std::nullopt);
        if (plan.chosenNumber) {
            effecthandlers::applyChosenNumber(card, controller, *plan.chosenNumber, plan.chosenNumberSecret, ges,
                                              undoSteps);
        }
        if (plan.chosenPlayerId >= 0) {
            effecthandlers::makeChosenPlayerEffect(card, plan.chosenPlayerId)->execute(ges, undoSteps);
        }
        if (!plan.chosenBranch.isEmpty()) {
            if (const rules::CardFace *face = serverrules::faceOf(library, card)) {
                const rules::ScriptAbility branch = rules::ScriptAbility::parse(face->svars.value(plan.chosenBranch));
                if (branch.api == QLatin1String("Pump") && plan.chosenBranch == QLatin1String("TributeNone")) {
                    // KW-TRIBUTE: the opponent declined, which "if tribute wasn't paid" reads.
                    card->setTributeDeclined(true);
                    ResolveUndoStep step;
                    step.kind = ResolveUndoStep::TributePaid;
                    step.playerId = controller->getPlayerId();
                    step.cardId = card->getId();
                    undoSteps.append(step);
                } else if (branch.api == QLatin1String("Animate")) {
                    card->setEnterHaste(true);
                    ResolveUndoStep step;
                    step.kind = ResolveUndoStep::EnterHaste;
                    step.playerId = controller->getPlayerId();
                    step.cardId = card->getId();
                    undoSteps.append(step);
                } else if (branch.api == QLatin1String("PutCounter")) {
                    if (plan.chosenBranch == QLatin1String("TributeCounter")) {
                        // KW-TRIBUTE: the opponent paid, which "if tribute wasn't paid" reads.
                        card->setTributePaid(true);
                        ResolveUndoStep step;
                        step.kind = ResolveUndoStep::TributePaid;
                        step.playerId = controller->getPlayerId();
                        step.cardId = card->getId();
                        undoSteps.append(step);
                    }
                    const QString type =
                        Server_Card::normalizeCounterType(branch.param(QStringLiteral("CounterType")).trimmed());
                    const int amount = effectsupport::replacedCounterCount(
                        library, serverrules::livePlayers(game), card, controller, type,
                        branch.param(QStringLiteral("CounterNum")).trimmed().toInt(), controller, enteringSet);
                    effecthandlers::addCounters(ges, controller, table, card, type, amount, &undoSteps);
                }
            }
        }

        if (plan.exileAsItEnters) {
            auto *chosen = qobject_cast<Server_Card *>(plan.exileChosen.data());
            if (chosen && chosen->getZoneChanges() != plan.exileChosenZoneChanges) {
                chosen = nullptr; // it left the graveyard meanwhile: a new object
            }
            exileAsEntered(game, controller, card, chosen, ges, undoSteps);
        }

        for (const EnterPlan::DevourChoice &dev : plan.devourChoices) {
            if (dev.reveal) {
                const QString type = QStringLiteral("+1/+1");
                const int amount = effectsupport::replacedCounterCount(
                    library, serverrules::livePlayers(game), card, controller, type,
                    revealFromHand(dev.targets) * dev.perCreature, controller, enteringSet);
                effecthandlers::addCounters(ges, controller, table, card, type, amount, &undoSteps);
                continue;
            }
            QList<QPair<Server_Player *, Server_Card *>> leaving;
            QList<QPair<QPointer<Server_Card>, rules::CardFacts>> devouredCards;
            for (const QPointer<QObject> &ptr : dev.targets) {
                if (auto *c = qobject_cast<Server_Card *>(ptr.data()); c && table->getCards().contains(c)) {
                    serverrules::noteSacrifice(game, controller, c);
                    devouredCards.append({c, serverrules::factsOf(library, c, true, false)});
                    leaving.append({controller, c});
                }
            }
            if (leaving.isEmpty()) {
                if (!card->getDevoured()) {
                    card->setDevoured(QList<rules::CardFacts>{});
                }
                continue;
            }
            ResolveRecord devourRecord;
            const auto moves =
                creaturedamage::moveZeroToughness(game, library, leaving, devourRecord, ges, controller->getPlayerId());
            undoSteps.append(devourRecord.steps);
            if (recordOut) {
                for (int pid : devourRecord.citysBlessingGrantedTo) {
                    if (!recordOut->citysBlessingGrantedTo.contains(pid)) {
                        recordOut->citysBlessingGrantedTo.append(pid);
                    }
                }
            }
            int devoured = 0;
            QList<rules::CardFacts> devouredFacts = card->getDevoured().value_or(QList<rules::CardFacts>{});
            for (int i = 0; i < moves.size(); ++i) {
                const creaturedamage::ZeroToughnessMove &move = moves[i];
                if (move.moved) {
                    ++devoured;
                    devouredFacts.append(devouredCards[i].second);
                    // T5b keyword actions: each card really was sacrificed to the devour question.
                    Server_Card *moved = devouredCards[i].first.data();
                    TriggerEvent event;
                    event.kind = rules::TriggerSpec::Event::Devoured;
                    event.subject = moved;
                    event.subjectZoneChanges = moved ? moved->getZoneChanges() : -1;
                    event.controllerId = controller->getPlayerId();
                    event.facts = devouredCards[i].second;
                    if (event.facts.nameless) {
                        event.faceDown = true;
                    } else if (moved) {
                        serverrules::applyPublicIdentity(event, moved);
                    } else {
                        event.name = move.name; // the public name captured before a token ceased to exist
                    }
                    event.turnPlayerId = game->getActivePlayer();
                    game->noteTriggerEvent(event);
                } else {
                    emitPreMoveRefusal(game, controller, card,
                                       {QStringLiteral("%1 stays: %2").arg(move.name, move.reason),
                                        QStringLiteral("sacrificing"), QStringLiteral("enter-copy")},
                                       ges);
                }
            }
            card->setDevoured(devouredFacts);
            const QString type = QStringLiteral("+1/+1");
            const int amount =
                effectsupport::replacedCounterCount(library, serverrules::livePlayers(game), card, controller, type,
                                                    devoured * dev.perCreature, controller, enteringSet);
            effecthandlers::addCounters(ges, controller, table, card, type, amount, &undoSteps);
        }

        applyNonInteractive(game, library, controller, card, plan, enteringSet, ges, &undoSteps);
        if (const rules::CardFace *finalFace = serverrules::printedFaceOf(library, card)) {
            if (!rules::checkSupport(*finalFace).etbVetoed && !plan.manualFallback) {
                const rules::EtbChooseSpec flip = rules::EtbChooseSpec::parse(*finalFace);
                if (plan.sacrificeAllPending && !flip.sacrificeAll.isEmpty()) {
                    ResolveRecord sacrifices;
                    sacrificeAllAsEntering(game, library, flip, controller, card, sacrifices, ges);
                    undoSteps.append(sacrifices.steps);
                    if (recordOut) {
                        for (int pid : sacrifices.citysBlessingGrantedTo) {
                            if (!recordOut->citysBlessingGrantedTo.contains(pid)) {
                                recordOut->citysBlessingGrantedTo.append(pid);
                            }
                        }
                    }
                }
                if (plan.coinFlipPending && flip.coinFlip) {
                    enterAsFlippedForm(game, *finalFace, flip, controller, card, undoSteps, ges);
                }
                card->setEtbReplacementApplied(true);
            }
        }
        if (plan.token) {
            tokensToRefresh.append(card);
        }
    }

    for (int effectId : effectsToRetire) {
        ResolveUndoStep step;
        if (effectsupport::retireEffectStatic(game, effectId, step)) {
            undoSteps.append(step);
        }
    }

    if (!tokensToRefresh.isEmpty()) {
        serverrules::BoardEvalScope evalScope(game, library);
        for (const Server_Card *token : tokensToRefresh) {
            refreshTokenHistory(game, library, token);
        }
    }

    game->refreshEnteredFacts(ges);
}

void EnterBatch::refreshTokenHistory(Server_Game *game,
                                     const rules::CardScriptLibrary &library,
                                     const Server_Card *token)
{
    if (game && token && !token->getFaceDown()) {
        serverrules::BoardEvalScope evalScope(game, library);
        refreshTokenMove(game->editTurnHistory(), library, token);
    }
}

void EnterBatch::run(Server_Game *game, GameEventStorage &ges, bool copiesOnly)
{
    const rules::CardScriptLibrary *library =
        game->getAutomateCardEffects() ? game->getRoom()->getServer()->getCardScriptLibrary() : nullptr;
    if (!library) {
        return;
    }

    // One enter event, one undo entry: the per-card copies, choices and the used-up Effect retire into one batch,
    // which recordEnterWork joins into the event's own record (or the command's Snapshot).
    ResolveRecord batchWork;
    batchWork.noSpell = true;
    batchWork.spellName = QStringLiteral("Enter battlefield");
    struct BatchCollector
    {
        Server_Game *game;
        ResolveRecord *previous;
        ResolveRecord *work;
        BatchCollector(Server_Game *_game, ResolveRecord *_work)
            : game(_game), previous(_game->enterWorkCollector()), work(_work)
        {
            game->setEnterWorkCollector(work);
        }
        ~BatchCollector()
        {
            game->setEnterWorkCollector(previous);
            game->recordEnterWork(*work);
        }
    } batchCollector(game, &batchWork);

    struct PendingItem
    {
        int eventIndex = -1;
        Server_Card *card = nullptr;
        Server_Player *controller = nullptr;
        EnterPlan plan;
        std::optional<PendingResolve> prompt;
    };

    QList<PendingItem> batch;
    QList<const Server_Card *> tokensToRefresh;
    for (int i = 0; i < game->pendingTriggerEvents.size(); ++i) {
        TriggerEvent &event = game->pendingTriggerEvents[i];
        if (event.kind != rules::TriggerSpec::Event::Entered || event.enterReplaced) {
            continue;
        }
        auto *card = qobject_cast<Server_Card *>(event.subject.data());
        Server_CardZone *table = card ? card->getZone() : nullptr;
        auto *controller = table ? qobject_cast<Server_Player *>(table->getPlayer()) : nullptr;
        if (event.token && card && !card->getFaceDown()) {
            tokensToRefresh.append(card);
        }
        if (!controller || controller->getConceded() || table->getName() != QLatin1String(ZoneNames::TABLE) ||
            card->getFaceDown() || card->isOfferedTrigger()) {
            if (!copiesOnly) {
                event.enterReplaced = true;
            }
            continue;
        }
        PendingItem item;
        item.eventIndex = i;
        item.card = card;
        item.controller = controller;
        item.plan = EnterPlan::fromEvent(game, event);
        batch.append(item);
    }

    if (!tokensToRefresh.isEmpty()) {
        serverrules::BoardEvalScope evalScope(game, *library);
        for (const Server_Card *token : tokensToRefresh) {
            refreshTokenMove(game->editTurnHistory(), *library, token);
        }
    }

    if (batch.isEmpty()) {
        return;
    }

    if (copiesOnly) {
        {
            serverrules::BoardEvalScope evalScope(game, *library);
            for (PendingItem &item : batch) {
                turnNightFaceUpOnEntry(game, *library, item.controller, item.card, ges);
                if (item.card->getEtbReplacementApplied()) {
                    continue;
                }
                if (std::optional<PendingResolve> q =
                        evaluateCopyOrChoiceOrDevour(game, *library, item.controller, item.card, item.plan, ges)) {
                    item.prompt = q;
                } else if (item.plan.manualFallback) {
                    game->getEnterPrompts().noteRefusedPlan(item.plan);
                } else if (const rules::CardFace *face = serverrules::printedFaceOf(*library, item.card);
                           face && !rules::checkSupport(*face).etbVetoed) {
                    item.card->setEtbReplacementApplied(true);
                }
            }
        }
        // t8-958b: an Effect's enter-as-a-copy line copied every matching card above; it is used up once, here.
        QList<int> usedEffects;
        for (PendingItem &item : batch) {
            for (int effectId : item.plan.retireEffectIds) {
                if (!usedEffects.contains(effectId)) {
                    usedEffects.append(effectId);
                }
            }
            item.plan.retireEffectIds.clear();
        }
        if (!usedEffects.isEmpty()) {
            ResolveRecord record;
            record.noSpell = true;
            record.spellName = QStringLiteral("Enter-as-a-copy effect used up");
            record.casterPlayerId = batch.first().controller->getPlayerId();
            for (int effectId : usedEffects) {
                ResolveUndoStep step;
                if (effectsupport::retireEffectStatic(game, effectId, step)) {
                    record.steps.append(step);
                }
            }
            if (!record.steps.isEmpty()) {
                game->recordEnterWork(record);
            }
        }
        for (const PendingItem &item : batch) {
            if (item.prompt) {
                game->getEnterPrompts().holdPlan(game, item.card, item.plan, item.prompt);
            }
        }
        return;
    }

    QList<PendingItem *> toHold;
    QList<PendingItem *> ready;
    {
        serverrules::BoardEvalScope evalScope(game, *library);
        for (PendingItem &item : batch) {
            turnNightFaceUpOnEntry(game, *library, item.controller, item.card, ges);
            const QSet<const Server_Card *> enteringSet = enteringWith(game, item.card);
            if (std::optional<EnterPlan> refused =
                    game->getEnterPrompts().takeRefusedPlan(item.card, item.plan.zoneChanges)) {
                item.plan = *refused;
            }
            if (!item.card->getEtbReplacementApplied() && !item.plan.manualFallback) {
                item.prompt = evaluateCopyOrChoiceOrDevour(game, *library, item.controller, item.card, item.plan, ges);
            }
            const rules::CardFace *face = serverrules::printedFaceOf(*library, item.card);
            if (!item.prompt && face) {
                if (!item.plan.copyManualFallback) {
                    item.prompt = evaluateTapAndUntap(game, *library, item.controller, item.card, *face, enteringSet,
                                                      item.plan, ges);
                }
                if (!item.prompt && !rules::checkSupport(*face).etbVetoed && !item.plan.manualFallback) {
                    item.card->setEtbReplacementApplied(true);
                }
            }
            if (item.prompt) {
                toHold.append(&item);
            } else {
                game->pendingTriggerEvents[item.eventIndex].enterReplaced = true;
                ready.append(&item);
            }
        }
        const bool promptsStayFresh = ready.isEmpty();
        for (const PendingItem *item : toHold) {
            game->getEnterPrompts().holdPlan(game, item->card, item->plan, item->prompt,
                                             promptsStayFresh && item->prompt.has_value());
        }

        for (PendingItem *item : ready) {
            const rules::CardFace *face = serverrules::printedFaceOf(*library, item->card);
            if (!face) {
                continue;
            }
            applyNonInteractive(game, *library, item->controller, item->card, item->plan,
                                enteringWith(game, item->card), ges);
            if (!rules::checkSupport(*face).etbVetoed && !item->plan.manualFallback) {
                item->card->setEtbReplacementApplied(true);
            }
        }
    }

    if (!ready.isEmpty()) {
        game->refreshEnteredFacts(ges);
    }
    game->openDeferredEnterPrompt(ges);
}
