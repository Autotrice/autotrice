#include "server_cast_restrictions.h"

#include "server_abilities.h"
#include "server_arrow.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_exiled_with.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_keyword_statics.h"
#include "server_play_permissions.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <functional>
#include <libcockatrice/rules/ability_facts.h>
#include <libcockatrice/rules/alt_cast_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cast_restriction.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/rules/cost_modifier.h>
#include <libcockatrice/rules/link_specs/cast_restrictions_link_spec.h>
#include <libcockatrice/rules/spell_ability_selector.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/rules/zone_words.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{

namespace
{

/// CR 601.2: a trigger set off by casting @p spell goes on the stack only after casting completes, so it never
/// blocks that spell's own payment. True for @p ref when it is such an offered trigger.
bool isOwnCastTrigger(const Server_Game *game, const StackRef &ref, const Server_Card *spell)
{
    const Server_AbstractPlayer *owner = game->getPlayer(ref.playerId);
    Server_CardZone *stack = owner ? owner->getZones().value(ZoneNames::STACK, nullptr) : nullptr;
    const Server_Card *item = stack ? stack->getCard(ref.cardId) : nullptr;
    return item && item->isOfferedTrigger() && item->getOfferedEventSpell() == spell;
}

struct Provider
{
    Server_Player *controller;
    const Server_Card *card;
    const rules::CardFace *face;
    rules::CastRestrictionStatic spec;
    const EffectStaticSource *effect = nullptr; ///< set when a running `DB$ Effect` hosts the static
};

QString zoneWord(const QString &zone)
{
    return rules::lowerForgeWordOrSelf(zone);
}

/// Every supported static of @p kind: those of the face-up permanents, and those of @p subject when it works from any
/// zone (`EffectZone$ All`) and is not on the battlefield. @p visit returns true to stop.
bool eachProvider(Server_Game *game,
                  const rules::CardScriptLibrary &library,
                  rules::CastRestrictionStatic::Kind kind,
                  const Server_Card *subject,
                  const std::function<bool(const Provider &)> &visit)
{
    BoardEvalScope evalScope(game, library);
    auto scan = [&](Server_Player *controller, const Server_Card *card, bool onlyEveryZone) {
        if (card->getFaceDown() || !exists(card)) {
            return false;
        }
        const rules::CardFace *printed = textBoxFaceOf(library, card);
        if (!printed || printed->statics.isEmpty()) {
            return false;
        }
        const rules::CardFace *face = faceOf(library, card);
        if (!face) {
            return false;
        }
        for (const rules::ScriptAbility &line : face->statics) {
            rules::CastRestrictionStatic spec = rules::CastRestrictionStatic::parse(line);
            if (spec.kind != kind || !spec.isSupported() || (onlyEveryZone && !spec.everyZone) || spec.commandZone ||
                spec.stackZone) {
                continue;
            }
            if (visit({controller, card, face, spec})) {
                return true;
            }
        }
        return false;
    };
    const auto holdersNow = [&] {
        QList<QPair<Server_Player *, const Server_Card *>> holders;
        for (Server_Player *player : livePlayers(game)) {
            for (const Server_Card *card : permanentsOf(player)) {
                const rules::CardFace *printed = textBoxFaceOf(library, card);
                if (printed && !printed->statics.isEmpty()) {
                    holders.append({player, card});
                }
            }
        }
        return holders;
    };
    BoardEvalCache *cache = activeEvalCache(game, library);
    if (cache && !cache->textStaticHolders) {
        cache->textStaticHolders = holdersNow();
    }
    // A copy: a visit may read something that starts the cache over.
    const auto holders = cache ? *cache->textStaticHolders : holdersNow();
    for (const auto &[player, card] : holders) {
        if (scan(player, card, false)) {
            return true;
        }
    }
    // A card in the command zone (a vanguard or scheme card) works through its `EffectZone$ Command` statics.
    for (Server_Player *player : livePlayers(game)) {
        Server_CardZone *command = player->getZones().value(ZoneNames::COMMAND, nullptr);
        if (!command) {
            continue;
        }
        for (const Server_Card *card : command->getCards()) {
            if (!card || card->getFaceDown() || card->isOfferedTrigger() || !exists(card)) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, card);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &line : face->statics) {
                rules::CastRestrictionStatic spec = rules::CastRestrictionStatic::parse(line);
                if (spec.kind != kind || !spec.isSupported() || !spec.commandZone || spec.everyZone) {
                    continue;
                }
                if (visit({player, card, face, spec})) {
                    return true;
                }
            }
        }
    }
    // SPLIT-SECOND: the statics of every spell on any player's stack work while that spell is there.
    for (Server_Player *player : livePlayers(game)) {
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK, nullptr);
        if (!stack) {
            continue;
        }
        for (const Server_Card *card : stack->getCards()) {
            if (!card || card->getFaceDown() || card->isOfferedTrigger() || !exists(card)) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, card);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &line : face->statics) {
                rules::CastRestrictionStatic spec = rules::CastRestrictionStatic::parse(line);
                if (spec.kind != kind || !spec.isSupported() || !spec.stackZone) {
                    continue;
                }
                if (visit({player, card, face, spec})) {
                    return true;
                }
            }
        }
    }
    // CAST-FLASH-EFFECT: a running `DB$ Effect` hosting the static; its source card may be anywhere.
    if (kind == rules::CastRestrictionStatic::CastWithFlash) {
        for (const EffectStaticSource &source : effectStaticSources(game, library)) {
            if (source.ability.api != QLatin1String("CastWithFlash")) {
                continue;
            }
            rules::CastRestrictionStatic spec = rules::CastRestrictionStatic::parse(source.ability);
            if (spec.kind != kind || !spec.isSupported() || spec.everyZone) {
                continue;
            }
            if (visit({source.controller, source.card, source.face, spec})) {
                return true;
            }
        }
    }
    // R3a1 CAST-RESTRICT-EFFECT: a running `DB$ Effect` hosting `Mode$ CantBeCast` ("players can't cast noncreature
    // spells this turn"), `CantBeActivated` ("that creature's activated abilities can't be activated") or
    // `NumLoyaltyAct` (a planeswalker may activate loyalty abilities twice).
    if (kind == rules::CastRestrictionStatic::CantBeCast || kind == rules::CastRestrictionStatic::CantBeActivated ||
        kind == rules::CastRestrictionStatic::NumLoyaltyAct) {
        const QList<EffectStaticSource> sources = effectStaticSources(game, library);
        for (const EffectStaticSource &source : sources) {
            rules::CastRestrictionStatic spec = rules::CastRestrictionStatic::forEffect(source.ability);
            if (spec.kind != kind || !spec.isSupported() || spec.everyZone || spec.commandZone) {
                continue;
            }
            if (visit({source.controller, source.card, source.face, spec, &source})) {
                return true;
            }
        }
    }
    if (subject && subject->getZone() && subject->getZone()->getName() != ZoneNames::TABLE) {
        auto *owner = qobject_cast<Server_Player *>(subject->getZone()->getPlayer());
        if (owner && scan(owner, subject, true)) {
            return true;
        }
    }
    return false;
}

QString providerName(const Provider &p)
{
    return p.card ? p.card->getName() : (p.effect ? p.effect->sourceName : QString());
}

/// Whether the provider's condition holds. Unknown (a form or SVar the server can't measure) counts as not holding:
/// a restriction is not enforced and a grant (flash, haste, extra loyalty activation) is not given on a guess, so an
/// unmeasurable condition neither forbids nor allows a cast on its own and manual play decides (CR 101.2).
bool conditionHolds(Server_Game *game, const rules::CardScriptLibrary &library, const Provider &p)
{
    if (!p.spec.condition.conditional) {
        return true;
    }
    return staticConditionMatch(game, library, livePlayers(game), p.spec.condition, *p.face, p.controller, p.card) ==
           rules::Match::Yes;
}

/// W23-1: whether @p caster controls more permanents of the qualifier's type than the static's controller. False when
/// either side's types can't be read, so an unreadable board never restricts (CR 101.2 needs a certain "can't").
bool casterHasMore(Server_Game *game, const rules::CardScriptLibrary &library, const Provider &p, int casterId)
{
    using Q = rules::CastRestrictionStatic::CasterQualifier;
    const char *type = p.spec.qualifier == Q::MoreCreatures   ? "Creature"
                       : p.spec.qualifier == Q::MoreArtifacts ? "Artifact"
                                                              : "Enchantment";
    bool readable = true;
    auto count = [&](const Server_Player *player) {
        int n = 0;
        for (const Server_Card *card : permanentsOf(player)) {
            const rules::CardFacts facts = factsOf(library, card, true, false, false, card);
            readable = readable && facts.typesKnown && !facts.typesMutable;
            n += facts.types.contains(QLatin1String(type)) ? 1 : 0;
        }
        return n;
    };
    int caster = -1;
    for (const Server_Player *player : livePlayers(game)) {
        if (player->getPlayerId() == casterId) {
            caster = count(player);
        }
    }
    const int controller = count(p.controller);
    return readable && caster >= 0 && caster > controller;
}

/// The `Caster$` suffixes that name a player relative to the static's source: the caster is the player the source
/// Aura enchants, who controls the permanent it enchants, or the player it attacks this combat.
bool casterSuffixHolds(Server_Game *game, const Provider &p, int casterId)
{
    using S = rules::CastRestrictionStatic::CasterSuffix;
    switch (p.spec.casterSuffix) {
        case S::None:
            return true;
        case S::EnchantedBy:
            return p.card && p.card->getEnchantedPlayerId() == casterId;
        case S::EnchantedController: {
            const Server_Card *host = p.card ? p.card->getParentCard() : nullptr;
            return host && host->getZone() && host->getZone()->getPlayer()->getPlayerId() == casterId;
        }
        case S::AttackedBySourceThisCombat: {
            const Server_Card *attacker = p.card;
            if (!attacker || !attacker->getZone()) {
                return false;
            }
            const CombatAttack *attack =
                game->getCombat().findAttack(attacker->getZone()->getPlayer()->getPlayerId(), attacker->getId());
            return attack && attack->defenderPlayerId == casterId;
        }
    }
    return false;
}

bool cardMatches(Server_Game *game,
                 const rules::CardScriptLibrary &library,
                 const Provider &p,
                 const Server_Card *card,
                 int cardControllerId)
{
    if (!p.spec.hasCard) {
        return true;
    }
    // `ValidCard$ Card.EffectSource`: the card the hosting Effect came from is the line's own source.
    if (p.spec.effectSource && (!p.card || card != p.card)) {
        return false;
    }
    rules::CardFacts facts = factsOf(library, card, cardControllerId == p.controller->getPlayerId(),
                                     p.card && card == p.card, p.card && p.card->getParentCard() == card, p.card);
    // `sharesNameWith ExiledWith` / `Remembered.ExiledWithSource` / `ValidExile Card.ExiledWithSource`: the cards the
    // hosting permanent exiled and still holds in exile; `sharesNameWith RememberedLKI`: the cards a hosting Effect
    // remembered. A slot nobody fills stays Unknown, so the restriction is never judged against a guessed set.
    const auto appendNameFacts = [&](rules::CardFacts::NameRef &names, const rules::CardFacts &cf) {
        rules::CardFacts::NameRef one;
        fillNameRefFromFacts(cf, one);
        names.known = names.known && one.known;
        for (const QString &name : one.names) {
            if (!names.names.contains(name)) {
                names.names.append(name);
            }
        }
        if (one.manaValues.known && names.manaValues.known) {
            for (const int value : one.manaValues.values) {
                if (!names.manaValues.values.contains(value)) {
                    names.manaValues.values.append(value);
                }
            }
        } else {
            names.manaValues.known = false;
        }
    };
    if (!p.effect && game && p.card) {
        const auto held = exiledWithHost(game, library, p.card, p.face);
        facts.exiledRef.names.known = held.has_value();
        facts.exiledRef.names.manaValues.known = held.has_value();
        for (const Server_Card *exiled : held.value_or(QSet<const Server_Card *>())) {
            const rules::CardFacts cf = factsOf(library, const_cast<Server_Card *>(exiled), false, false, false);
            appendNameFacts(facts.exiledRef.names, cf);
        }
    } else if (p.effect && p.effect->remembers) {
        facts.rememberedRef.names.known = true;
        facts.rememberedRef.names.manaValues.known = true;
        facts.rememberedRef.names.names = p.effect->rememberedNames; // kept after the card has moved on
        for (const Server_Card *remembered : p.effect->remembered) {
            const rules::CardFacts cf = factsOf(library, const_cast<Server_Card *>(remembered), false, false, false);
            appendNameFacts(facts.rememberedRef.names, cf);
        }
    }
    if (p.effect) {
        markRemembered(facts, *p.effect, card); // `Card.IsRemembered`: the set the hosting Effect holds
        // 504: `Card.NamedCard` / `Card.ChosenColor` read the choice the Effect's spell made; the source card that
        // hosts the line never had it.
        if (!p.effect->chosenName.isEmpty()) {
            facts.sourceChosenKnown = true;
            facts.sourceChosenName = p.effect->chosenName;
        }
        if (!p.effect->chosenColor.isEmpty()) {
            facts.sourceChosenKnown = true;
            facts.sourceChosenColor = p.effect->chosenColor;
        }
    }
    return p.spec.card.matches(facts) == rules::Match::Yes;
}

/// W23-1: `cmcGT$ Land` / `cmcGT$ N`: whether @p spell's mana value is greater than the caster's land count (or N).
/// False when the spell's mana value or a land's type can't be read, so an unreadable board never restricts; an
/// unreadable land count is recorded as a gap.
bool spellCmcExceeds(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     const Provider &p,
                     const Server_Card *spell,
                     int casterId)
{
    using C = rules::CastRestrictionStatic::CmcGreater;
    const rules::CardFacts spellFacts =
        factsOf(library, spell, spell->getZone()->getPlayer()->getPlayerId() == p.controller->getPlayerId(),
                spell == p.card, false, p.card);
    if (!spellFacts.cmcKnown) {
        return false;
    }
    int limit = p.spec.cmcFixed;
    if (p.spec.cmcGreater == C::CasterLands) {
        if (anyTypeChangingStatic(livePlayers(game), library)) {
            // Fails open (the cast stays allowed), but on record: a static may have turned permanents into or out of
            // lands.
            gaplog::noteResolveGap(
                game, QStringLiteral("refused:cast"), providerName(p), {}, QStringLiteral("CantBeCast"),
                QStringLiteral("cmcGT$ Land: a static changes permanent types"), QStringLiteral("cast"));
            return false;
        }
        limit = -1;
        for (const Server_Player *player : livePlayers(game)) {
            if (player->getPlayerId() != casterId) {
                continue;
            }
            limit = 0;
            for (const Server_Card *card : permanentsOf(player)) {
                const rules::CardFacts facts = factsOf(library, card, true, false, false, card);
                if (!facts.typesKnown || facts.typesMutable) {
                    // Fails open (the cast stays allowed), but on record: the land count can't be read.
                    gaplog::noteResolveGap(
                        game, QStringLiteral("refused:cast"), providerName(p), {}, QStringLiteral("CantBeCast"),
                        QStringLiteral("cmcGT$ Land: a permanent's types can't be read"), QStringLiteral("cast"));
                    return false;
                }
                limit += facts.types.contains(QLatin1String("Land")) ? 1 : 0;
            }
        }
        if (limit < 0) {
            gaplog::noteResolveGap(game, QStringLiteral("refused:cast"), providerName(p), {},
                                   QStringLiteral("CantBeCast"),
                                   QStringLiteral("cmcGT$ Land: the caster was not found"), QStringLiteral("cast"));
            return false;
        }
    }
    return spellFacts.cmc > limit;
}

/// The shared `Spell.<prop>` facts of @p spell, which @p caster is casting: its card facts, the targets its arrows
/// name (only on the stack) and the X announced for the cast (-1: not known yet).
rules::SpellAbilityFacts spellSelectorFacts(const rules::CardScriptLibrary &library,
                                            const Server_Player *caster,
                                            const Server_Card *spell,
                                            int xValue)
{
    rules::SpellAbilityFacts facts;
    facts.isSpell = true;
    const auto *zonePlayer = spell->getZone() ? qobject_cast<Server_Player *>(spell->getZone()->getPlayer()) : nullptr;
    facts.spell = factsOf(library, spell, zonePlayer && caster && zonePlayer == caster, true, false, spell);
    if (caster && spell->getZone() && spell->getZone()->getName() == ZoneNames::STACK) {
        for (const Server_Arrow *arrow : caster->getArrows()) {
            if (!arrow || arrow->getStartCard() != spell) {
                continue;
            }
            const auto *target = dynamic_cast<const Server_Card *>(arrow->getTargetItem());
            if (!target) {
                continue; // a player target: a card selector never matches it
            }
            const auto *owner =
                target->getZone() ? qobject_cast<Server_Player *>(target->getZone()->getPlayer()) : nullptr;
            facts.targetsKnown = true;
            facts.targets.append(factsOf(library, target, owner && caster && owner == caster, false, false, spell));
        }
    }
    facts.xKnown = xValue >= 0;
    facts.x = qMax(0, xValue);
    return facts;
}

} // namespace

QString activationRefusal(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          int activatorId,
                          const Server_Card *source,
                          const rules::ScriptAbility *ability,
                          bool manaAbilityTaps,
                          const rules::CardFace *face,
                          bool *timing)
{
    if (!game->getAutomateCardEffects() || !source->getZone()) {
        return {};
    }
    // API-SMALL-4: Detain. Its activated abilities (mana abilities too) can't be activated until the detainer's next
    // turn.
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (buff.detainedBy >= 0 && buff.targetCardId == source->getId() &&
            buff.targetPlayerId == source->getZone()->getPlayer()->getPlayerId() &&
            source->getZone()->getName() == ZoneNames::TABLE) {
            return QStringLiteral("%1 can't be activated: it is detained").arg(source->getName());
        }
    }
    using Sa = rules::CastRestrictionStatic::SaKind;
    static const rules::CardFace noFace;
    const bool isMana = !ability || rules::isManaAbility(face ? *face : noFace, *ability);
    const bool isLoyalty = ability && rules::isLoyaltyAbility(*ability);
    const bool isPowerUp = ability && rules::CastRestrictionsLinkSpec(*ability).powerUp().trimmed().compare(
                                          QLatin1String("True"), Qt::CaseInsensitive) == 0;
    // `Activated.hasTapCost`: the cost has the {T} symbol; an activation whose ability is unknown can't be told apart.
    // A mana ability reached through Command_TapForMana has no ScriptAbility; the caller says whether it taps.
    const bool hasTapCost =
        ability ? rules::Cost::parse(rules::CastRestrictionsLinkSpec(*ability).cost()).tap : manaAbilityTaps;
    const QString zone = zoneWord(source->getZone()->getName());
    const int sourceControllerId = source->getZone()->getPlayer()->getPlayerId();
    QString reason;
    eachProvider(game, library, rules::CastRestrictionStatic::CantBeActivated, source, [&](const Provider &p) {
        if (p.spec.rememberedCaster &&
            (!p.effect || !p.effect->remembersPlayer || !p.effect->rememberedPlayers.contains(activatorId))) {
            return false; // only the players the hosting Effect remembered
        }
        if ((p.spec.sa == Sa::ActivatedNoMana && isMana) || (p.spec.sa == Sa::Loyalty && !isLoyalty) ||
            (p.spec.sa == Sa::ActivatedTapCost && !hasTapCost)) {
            return false;
        }
        if (!p.spec.saSelector.source.isEmpty()) {
            // A compound `Activated.` filter (`Activated.!ManaAbility+!Loyalty`): the parser accepts only kinds read
            // here, so every fact it names is known.
            rules::SpellAbilityFacts facts;
            facts.isActivatedAbility = true;
            facts.isManaAbility = isMana;
            facts.isLoyaltyAbility = isLoyalty;
            facts.isTapCost = hasTapCost;
            facts.isPowerUpAbility = isPowerUp;
            facts.isCyclingAbility = ability && ability->api == QLatin1String("Cycling");
            if (p.spec.saSelector.matches(facts) == rules::Match::No) {
                return false;
            }
        }
        if (!casterSuffixHolds(game, p, activatorId)) {
            return false; // `Activator$ Player.EnchantedBy`
        }
        if (p.spec.combatOnly && (game->turn().getActivePhase() < 4 || game->turn().getActivePhase() > 8)) {
            return false; // W23-1: `Phases$ BeginCombat->EndCombat`
        }
        if (!p.spec.affectedZones.contains(zone) ||
            !p.spec.affectsCaster(activatorId == p.controller->getPlayerId(),
                                  activatorId == game->turn().getActivePlayer()) ||
            !cardMatches(game, library, p, source, sourceControllerId) || !conditionHolds(game, library, p)) {
            return false;
        }
        reason = QStringLiteral("%1 can't be activated: %2 forbids it").arg(source->getName(), providerName(p));
        if (timing) {
            // A line tied to a phase or to whose turn it is lifts by itself.
            *timing = p.spec.combatOnly || p.spec.activeFilter != rules::CastRestrictionStatic::ActiveFilter::Any;
        }
        return true;
    });
    return reason;
}

bool activationHasFlash(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        int activatorId,
                        const Server_Card *source,
                        bool equipAbility)
{
    if (!game->getAutomateCardEffects() || !source->getZone()) {
        return false;
    }
    const int sourceControllerId = source->getZone()->getPlayer()->getPlayerId();
    return eachProvider(game, library, rules::CastRestrictionStatic::CastWithFlash, source, [&](const Provider &p) {
        const bool kindMatches = p.spec.sa == rules::CastRestrictionStatic::SaKind::Loyalty ||
                                 (equipAbility && p.spec.sa == rules::CastRestrictionStatic::SaKind::Equip);
        return kindMatches &&
               p.spec.affectsCaster(activatorId == p.controller->getPlayerId(),
                                    activatorId == game->turn().getActivePlayer()) &&
               cardMatches(game, library, p, source, sourceControllerId) && conditionHolds(game, library, p);
    });
}

bool activatesAsIfHaste(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *source)
{
    if (!game->getAutomateCardEffects() || !source->getZone()) {
        return false;
    }
    const int sourceControllerId = source->getZone()->getPlayer()->getPlayerId();
    return eachProvider(game, library, rules::CastRestrictionStatic::ActivateAsIfHaste, source, [&](const Provider &p) {
        return cardMatches(game, library, p, source, sourceControllerId) && conditionHolds(game, library, p);
    });
}

int loyaltyActivationLimit(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *source)
{
    if (!game->getAutomateCardEffects()) {
        return 1;
    }
    bool twice = false;
    int additional = 0;
    eachProvider(game, library, rules::CastRestrictionStatic::NumLoyaltyAct, nullptr, [&](const Provider &p) {
        if (cardMatches(game, library, p, source, source->getZone()->getPlayer()->getPlayerId()) &&
            conditionHolds(game, library, p)) {
            // OnlySourceAbs$: the extra activations are the source card's alone.
            if (p.spec.onlySourceAbs && p.card != source) {
                return false;
            }
            twice |= p.spec.loyaltyTwice;
            additional += p.spec.loyaltyAdditional;
        }
        return false; // every provider counts
    });
    return (twice ? 2 : 1) + additional;
}

QString castRestriction(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        int casterId,
                        const Server_Card *spell,
                        const QString &originZone,
                        bool alreadyCounted)
{
    if (!game->getAutomateCardEffects()) {
        return {};
    }
    int priorCasts = -1; // unknown until a static needs it
    QString reason;
    // #1986: a face-down spell (morph, disguise, cloak) is judged on its public face-down facts, and its hidden name
    // never reaches the reason text every player sees.
    const QString spellName = spell->getFaceDown() ? QStringLiteral("a face-down spell") : spell->getName();
    eachProvider(game, library, rules::CastRestrictionStatic::CantBeCast, spell, [&](const Provider &p) {
        if (p.spec.rememberedCaster &&
            (!p.effect || !p.effect->remembersPlayer || !p.effect->rememberedPlayers.contains(casterId))) {
            return false; // only the players the hosting Effect remembered
        }
        if (!p.spec.affectsCaster(casterId == p.controller->getPlayerId(),
                                  casterId == game->turn().getActivePlayer()) ||
            (!p.spec.origins.isEmpty() && !p.spec.origins.contains(zoneWord(originZone))) ||
            (p.spec.notFromCasterHand && zoneWord(originZone) == QLatin1String("hand")) ||
            !cardMatches(game, library, p, spell, casterId) || !conditionHolds(game, library, p)) {
            return false;
        }
        if (p.spec.cmcGreater != rules::CastRestrictionStatic::CmcGreater::None &&
            !spellCmcExceeds(game, library, p, spell, casterId)) {
            return false;
        }
        if (p.spec.qualifier != rules::CastRestrictionStatic::CasterQualifier::None &&
            !casterHasMore(game, library, p, casterId)) {
            return false;
        }
        if (p.spec.casterMostPermanents) {
            // `Caster$ Player.withMostPermanentInPlay`: only the unique leader in permanents is restricted.
            Server_Player *caster = nullptr;
            for (Server_Player *player : serverrules::livePlayers(game)) {
                if (player->getPlayerId() == casterId) {
                    caster = player;
                }
            }
            if (!caster || serverrules::controlsMostPermanents(caster) != true) {
                return false;
            }
        }
        if (p.spec.casterAttackedThisTurn) {
            // I1: only a caster who declared an attack with a creature this turn (a record is kept per attacking
            // player).
            const auto history = game->getTurnHistory();
            if (!history || history->attackedOpponentsByPlayer.value(casterId).isEmpty()) {
                return false;
            }
        }
        if (!casterSuffixHolds(game, p, casterId)) {
            return false;
        }
        if (p.spec.combatOnly && (game->turn().getActivePhase() < 4 || game->turn().getActivePhase() > 8)) {
            return false;
        }
        if (p.spec.sorcerySpeedOnly) {
            bool otherOnStack = false;
            for (const StackRef &ref : game->stack().getStackOrder()) {
                otherOnStack |=
                    !(ref.playerId == spell->getZone()->getPlayer()->getPlayerId() && ref.cardId == spell->getId()) &&
                    !isOwnCastTrigger(game, ref, spell);
            }
            const int phase = game->turn().getActivePhase();
            if (game->turn().getActivePlayer() == casterId && (phase == 3 || phase == 9) && !otherOnStack) {
                return false;
            }
            reason = QStringLiteral("%1 allows casting %2 only at sorcery speed").arg(providerName(p), spellName);
            return true;
        }
        if (p.spec.numLimit > 0) {
            const auto history = game->getTurnHistory();
            if (!history || history->castsTruncated) {
                return false;
            }
            // Only the caster's earlier spells that match ValidCard$ count; one that can't be told apart doesn't.
            priorCasts = 0;
            for (const rules::TurnCast &cast : history->casts) {
                if (cast.casterId == casterId &&
                    (!p.spec.hasCard || p.spec.card.matches(cast.spell.card) == rules::Match::Yes)) {
                    ++priorCasts;
                }
            }
            if (alreadyCounted && priorCasts > 0) {
                // The spell being paid for matched ValidCard$ (cardMatches above) and was recorded when it reached the
                // stack, wherever it now sits among later casts; take it out so it isn't its own second spell.
                --priorCasts;
            }

            if (priorCasts < p.spec.numLimit) {
                return false;
            }
            reason = QStringLiteral("%1 limits spells cast each turn to %2").arg(providerName(p)).arg(p.spec.numLimit);
            return true;
        }
        reason = QStringLiteral("%1 forbids casting %2").arg(providerName(p), spellName);
        return true;
    });
    return reason;
}

bool castNeedsFlash(Server_Game *game, int casterId, const Server_Card *spell)
{
    constexpr int mainPhase1 = 3;
    constexpr int mainPhase2 = 9;
    const int phase = game->turn().getActivePhase();
    const Server_CardZone *zone = spell ? spell->getZone() : nullptr;
    const Server_Player *owner = zone ? qobject_cast<const Server_Player *>(zone->getPlayer()) : nullptr;
    bool otherOnStack = false;
    for (const StackRef &ref : game->stack().getStackOrder()) {
        otherOnStack |= !(owner && ref.playerId == owner->getPlayerId() && ref.cardId == spell->getId()) &&
                        !isOwnCastTrigger(game, ref, spell);
    }
    return !(game->turn().getActivePlayer() == casterId && (phase == mainPhase1 || phase == mainPhase2) &&
             !otherOnStack);
}

namespace
{
/// Whether @p spell cast by @p casterId has instant-speed permission from anything but the MayFlash* keywords: a
/// printed Flash, a granted one (an unreadable grant counts as granted, so nothing is refused on it), a
/// CastWithFlash static, or a play permission. @p xValue as in castTimingRefusal.
bool flashPermission(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     int casterId,
                     const Server_Card *spell,
                     const rules::CardFace &face,
                     int xValue)
{
    if (face.keywords.contains(QLatin1String("Flash"))) {
        return true;
    }
    const GrantedKeywords granted = grantedKeywordsOf(game, library, spell);
    if (granted.unknown || granted.keywords.contains(QLatin1String("Flash"))) {
        return true;
    }
    // The shared `Spell.<prop>` facts: X announced by the cast (-1: unknown; a cost without X is X=0), and the
    // targets the arrows from this spell name.
    int x = xValue;
    if (x < 0) {
        const rules::ManaCost printed = rules::ManaCost::parse(face.manaCost);
        if (printed.valid && printed.xCount() == 0) {
            x = 0;
        }
    }
    const Server_Player *caster = nullptr;
    for (Server_Player *player : livePlayers(game)) {
        if (player->getPlayerId() == casterId) {
            caster = player;
        }
    }
    const rules::SpellAbilityFacts spellFacts = spellSelectorFacts(library, caster, spell, x);
    const bool flash =
        eachProvider(game, library, rules::CastRestrictionStatic::CastWithFlash, spell, [&](const Provider &p) {
            return (p.spec.sa == rules::CastRestrictionStatic::SaKind::Spell ||
                    p.spec.sa == rules::CastRestrictionStatic::SaKind::Any) &&
                   p.spec.affectsCaster(casterId == p.controller->getPlayerId(),
                                        casterId == game->turn().getActivePlayer()) &&
                   cardMatches(game, library, p, spell, casterId) && conditionHolds(game, library, p) &&
                   (p.spec.flashPhase < 0 || game->turn().getActivePhase() == p.spec.flashPhase) &&
                   (p.spec.turnOwner == rules::CastRestrictionStatic::TurnOwner::Any ||
                    (game->turn().getActivePlayer() == p.controller->getPlayerId()) ==
                        (p.spec.turnOwner == rules::CastRestrictionStatic::TurnOwner::You)) &&
                   // Spell.<prop>: a No never grants flash; Unknown fails open (a cast is not refused on a fact the
                   // server could not read), like an unreadable Flash grant above.
                   p.spec.saSelector.matches(spellFacts) != rules::Match::No;
        });
    return flash || castFlashThroughPermission(game, casterId, spell) ||
           castFlashThroughPriceOnlyStatic(game, library, casterId, spell);
}
} // namespace

/// Whether the printed face has `K:MayFlashSac` (cast as though it had flash, sacrificed later).
static bool hasMayFlashSac(const rules::CardFace &face)
{
    for (const QString &keyword : face.keywords) {
        if (keyword.trimmed().compare(QLatin1String("MayFlashSac"), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

/// Shared by mayFlashKeywordIsUsed (MayFlashCost) and mayFlashSacIsUsed (MayFlashSac).
static bool mayFlashUsed(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         int casterId,
                         const Server_Card *spell,
                         int xValue,
                         bool payingAltCost,
                         bool sacKeyword)
{
    const rules::CardFace *face = serverrules::printedFaceOf(library, spell);
    if (!face) {
        return false;
    }
    bool hasMayFlash = false;
    if (sacKeyword) {
        hasMayFlash = hasMayFlashSac(*face);
    } else {
        for (const QString &keyword : face->keywords) {
            bool isMayFlash = false;
            rules::CostModifier::fromMayFlashKeyword(keyword, true, &isMayFlash);
            hasMayFlash |= isMayFlash;
        }
    }
    if (!hasMayFlash) {
        return false;
    }
    // An instant needs no flash, and neither does a Sneak cast in the declare blockers window (KW-SNEAK).
    const QStringList types = face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (types.contains(QLatin1String("Instant"))) {
        return false;
    }
    if (payingAltCost && game->turn().getActivePhase() == combat::DECLARE_BLOCKERS_PHASE) {
        for (const QString &keyword : face->keywords) {
            if (rules::AltCastSpec::parse(keyword).kind == rules::AltCastSpec::Sneak) {
                return false;
            }
        }
    }
    if (!castNeedsFlash(game, casterId, spell)) {
        return false;
    }
    return !flashPermission(game, library, casterId, spell, *face, xValue);
}

bool mayFlashKeywordIsUsed(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           int casterId,
                           const Server_Card *spell,
                           int xValue,
                           bool payingAltCost)
{
    return mayFlashUsed(game, library, casterId, spell, xValue, payingAltCost, false);
}

bool mayFlashSacIsUsed(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       int casterId,
                       const Server_Card *spell,
                       int xValue,
                       bool payingAltCost)
{
    return mayFlashUsed(game, library, casterId, spell, xValue, payingAltCost, true);
}

QString castTimingRefusal(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          int casterId,
                          const Server_Card *spell,
                          bool payingAltCost,
                          int xValue)
{
    if (!game->getAutomateCardEffects() || spell->getFaceDown()) {
        return {};
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, spell);
    if (!face) {
        return {};
    }
    // ACTIVATION-PHASES: "Cast this spell only during ..." holds for instants too.
    if (const QString why = spellPhaseRefusal(game, *face, spell->getName()); !why.isEmpty()) {
        return why;
    }
    // "Cast this spell only during your turn / an opponent's turn" (PlayerTurn$ / OpponentTurn$ True on the SP line).
    for (const rules::ScriptAbility &line : face->abilities) {
        if (line.kind != QLatin1String("SP")) {
            continue;
        }
        const bool ownTurn = game->turn().getActivePlayer() == casterId;
        const auto saysTrue = [](const QString &value) {
            return value.trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
        };
        const rules::CastRestrictionsLinkSpec spec(line);
        const bool mine = saysTrue(spec.playerTurn());
        const bool theirs = saysTrue(spec.opponentTurn());
        // Both on one line is not a form the support check reads, so it refuses nothing here.
        if (mine != theirs && ownTurn != mine) {
            return mine ? QStringLiteral("%1 can be cast only during your turn").arg(spell->getName())
                        : QStringLiteral("%1 can be cast only during an opponent's turn").arg(spell->getName());
        }
    }
    // CAST-SVAR: "Cast this spell only if ..." (CheckSVar$ / SVarCompare$, IsPresent$ / PresentCompare$ ... on the SP
    // line) is measured when the spell is cast, like an activated ability's activation gate (server_abilities).
    // `Condition$` (Kicked, Delirium, OptionalCost ...) is not: it is judged when the spell resolves, so it never
    // refuses the cast (#1919), and neither is the resolver's `ConditionPresent$` family (#1974). A measurable gate
    // the board can't judge now (Unknown), or one it can't read, refuses rather than guess: the players cast it by
    // hand.
    for (const rules::ScriptAbility &line : face->abilities) {
        if (line.kind != QLatin1String("SP")) {
            continue;
        }
        rules::ScriptAbility gateOnly = line;
        gateOnly.params.clear();
        // Every key StaticCondition reads for a cast restriction, and no resolve-only condition key.
        static const QSet<QString> castGateKeys = {
            QStringLiteral("CheckSVar"),         QStringLiteral("SVarCompare"),    QStringLiteral("CheckSecondSVar"),
            QStringLiteral("SecondSVarCompare"), QStringLiteral("CheckThirdSVar"), QStringLiteral("ThirdSVarCompare"),
            QStringLiteral("IsPresent"),         QStringLiteral("PresentCompare"), QStringLiteral("PresentZone"),
            QStringLiteral("PresentPlayer"),     QStringLiteral("PresentDefined"), QStringLiteral("IsPresent2"),
            QStringLiteral("PresentCompare2"),   QStringLiteral("PresentZone2"),   QStringLiteral("PresentPlayer2")};
        for (const auto &pair : line.params) {
            if (castGateKeys.contains(pair.first)) {
                gateOnly.params.append(pair);
            }
        }
        const rules::StaticCondition gate = rules::StaticCondition::parseParams(gateOnly);
        if (!gate.conditional) {
            continue;
        }
        if (!gate.isSupported()) {
            // A cast restriction the server can't read is never let through silently.
            return QStringLiteral("Can't read %1's cast condition; cast it by hand").arg(spell->getName());
        }
        Server_Player *caster =
            spell->getZone() ? qobject_cast<Server_Player *>(spell->getZone()->getPlayer()) : nullptr;
        if (!caster) {
            break;
        }
        const QList<Server_Player *> players = serverrules::livePlayers(game);
        const std::shared_ptr<const rules::BoardView> board = serverrules::buildBoardShared(
            players, library, caster, spell, serverrules::anyTypeChangingStatic(players, library));
        const rules::Match verdict = gate.evaluate(gate.measure(*board, face->svars));
        if (verdict == rules::Match::No) {
            return QStringLiteral("%1 can't be cast now (its condition is not met)").arg(spell->getName());
        }
        // A gate whose count the rules can't measure at all is already a manual reason on the card (script_support),
        // so the players judge it; only a measurable gate the board can't answer now refuses.
        if (verdict == rules::Match::Unknown && gate.measurable(face->svars)) {
            return QStringLiteral("Can't tell whether %1's cast condition is met; cast it by hand")
                .arg(spell->getName());
        }
        break;
    }
    const QStringList types = face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (types.contains(QLatin1String("Instant"))) {
        return {};
    }
    // KW-SNEAK: the declare blockers window belongs to the Sneak alternative cost, not to a Sneak card cast for its
    // normal mana cost; whether the cost returns an attacker is checked when it is paid.
    if (payingAltCost && game->turn().getActivePhase() == combat::DECLARE_BLOCKERS_PHASE) {
        for (const QString &keyword : face->keywords) {
            if (rules::AltCastSpec::parse(keyword).kind == rules::AltCastSpec::Sneak) {
                return {};
            }
        }
    }
    if (!castNeedsFlash(game, casterId, spell)) {
        return {};
    }
    // Instant speed is needed from here on: a printed Flash, a granted one (undecidable grants count as granted, so
    // an unreadable board never refuses), a CastWithFlash static, or a play permission.
    if (flashPermission(game, library, casterId, spell, *face, xValue)) {
        return {};
    }
    // FLASH-FOR-A-PRICE: MayFlashCost:<n> lets the spell be cast as though it had flash, charging {n} more (the cost
    // payer adds it, see costChanges); a MayFlashCost the server can't read grants nothing. MayFlashSac grants it
    // too; the payment marks the spell and its permanent is sacrificed at the end step (an EndStepDuty).
    if (hasMayFlashSac(*face)) {
        return {};
    }
    for (const QString &keyword : face->keywords) {
        bool isMayFlash = false;
        const rules::CostModifier mayFlash = rules::CostModifier::fromMayFlashKeyword(keyword, true, &isMayFlash);
        if (isMayFlash && mayFlash.isSupported()) {
            return {};
        }
    }
    return QStringLiteral("%1 can only be cast in its owner's main phase with an empty stack (sorcery speed)")
        .arg(spell->getName());
}

} // namespace serverrules
