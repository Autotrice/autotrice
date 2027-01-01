#include "server_cant_target.h"

#include "effect_handler.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <algorithm>
#include <functional>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/link_specs/cant_target_link_spec.h>
#include <libcockatrice/rules/protection_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{

bool ignoresTargetProtection(Server_Game *game,
                             const rules::CardScriptLibrary &library,
                             const Server_Player *caster,
                             const Server_Card *card,
                             const Server_Player *player,
                             bool hexproof)
{
    if (!game || !game->getAutomateCardEffects() || !caster || (!card && !player)) {
        return false;
    }
    // One line of a static: @p entry is the Effect hosting it (null for a printed line on a permanent), @p controller
    // the player who controls the host and @p host the card carrying it.
    const auto lineIgnores = [&](const rules::ScriptAbility &line, const Server_Player *controller,
                                 const Server_Card *host, const EffectStaticSource *entry) {
        const rules::IgnoreProtectionStatic spec = rules::IgnoreProtectionStatic::parse(line);
        if (!spec.isSupported() || spec.hexproof != hexproof) {
            return false;
        }
        const bool casterControls = caster->getPlayerId() == controller->getPlayerId();
        if (spec.rememberedActivator) {
            if (!entry || !entry->rememberedPlayers.contains(caster->getPlayerId())) {
                return false;
            }
        } else if (!spec.activatorMatches(casterControls)) {
            return false;
        }
        if (player) {
            return spec.playerMatches(player->getPlayerId() == controller->getPlayerId());
        }
        if (!spec.hasCard || !card->getZone()) {
            return false;
        }
        if (spec.effectSource) {
            return host && card == host;
        }
        const int cardControllerId = card->getZone()->getPlayer()->getPlayerId();
        rules::CardFacts facts =
            factsOf(library, card, cardControllerId == controller->getPlayerId(), card == host, false, host);
        if (entry) {
            markRemembered(facts, *entry, card);
        }
        return spec.card.matches(facts) == rules::Match::Yes;
    };
    for (const EffectStaticSource &entry : effectStaticSources(game, library)) {
        if (entry.controller && lineIgnores(entry.ability, entry.controller, entry.card, &entry)) {
            return true;
        }
    }
    // A printed `S:Mode$ IgnoreHexproof | IgnoreShroud` line on a face-up permanent (Glaring Spotlight, Kaya, Bane of
    // the Dead, Nowhere to Run) applies while that permanent is on the battlefield.
    for (Server_Player *controller : livePlayers(game)) {
        for (const Server_Card *host : permanentsOf(controller)) {
            if (host->getFaceDown() || !exists(host)) {
                continue;
            }
            const rules::CardFace *face = faceOf(library, host);
            for (const rules::ScriptAbility &line : face ? face->statics : QList<rules::ScriptAbility>()) {
                if (line.api == QLatin1String("IgnoreHexproof") || line.api == QLatin1String("IgnoreShroud")) {
                    if (lineIgnores(line, controller, host, nullptr)) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

namespace
{

struct Provider
{
    Server_Player *controller;
    const Server_Card *card;
    const rules::CardFace *face;
    rules::CantTargetStatic spec;
    const EffectStaticSource *effect = nullptr; ///< set when an Effect hosts the static
};

QString zoneWord(const QString &zone)
{
    if (zone == ZoneNames::TABLE) {
        return QStringLiteral("battlefield");
    }
    if (zone == ZoneNames::HAND) {
        return QStringLiteral("hand");
    }
    if (zone == ZoneNames::GRAVE) {
        return QStringLiteral("graveyard");
    }
    if (zone == ZoneNames::EXILE) {
        return QStringLiteral("exile");
    }
    return zone;
}

/// CANT-TARGET SourceCanOnlyTarget: the `ValidTgts$` lines of the spell or ability @p targeting stands for. A spell
/// is its face's own spell ability lines (a modal spell is judged on each), an activated ability its line, a trigger
/// the trigger's line. Empty when none can be read.
QStringList targetLinesOf(const rules::CardScriptLibrary &library, const Server_Card *targeting)
{
    if (!targeting) {
        return {};
    }
    if (targeting->isOfferedTrigger()) {
        const Server_Card *source = targeting->getOfferedTriggerSource();
        const rules::CardFace *face = source ? faceOf(library, source) : nullptr;
        if (!face) {
            return {};
        }
        rules::ScriptAbility line;
        if (targeting->isOfferedAbility()) {
            if (!rules::AttachSpec::activatedAbility(*face, targeting->getOfferedAbility(), line)) {
                return {};
            }
        } else {
            const int index = targeting->getOfferedTrigger();
            if (index < 0 || index >= face->triggers.size()) {
                return {};
            }
            line = face->triggers[index];
        }
        return rules::CantTargetLinkSpec(line).hasValidTgts() ? QStringList{rules::CantTargetLinkSpec(line).validTgts()}
                                                              : QStringList{};
    }
    const rules::CardFace *face = faceOf(library, targeting);
    QStringList lines;
    for (const rules::ScriptAbility &ability : face ? face->abilities : QList<rules::ScriptAbility>()) {
        if (ability.kind == QLatin1String("SP") && rules::CantTargetLinkSpec(ability).hasValidTgts()) {
            lines.append(rules::CantTargetLinkSpec(ability).validTgts());
        }
    }
    return lines;
}

/// CANT-TARGET SourceCanOnlyTarget: whether @p targeting can target only what @p limit names: every target line it
/// has requires every word @p limit requires. A line with a player alternative or a word the limit doesn't require
/// answers no, so only a sure "only" refuses.
bool targetsOnly(const rules::CardScriptLibrary &library,
                 const Server_Card *targeting,
                 const rules::ValidSelector &limit)
{
    const QStringList required = limit.requiredWords();
    const QStringList lines = targetLinesOf(library, targeting);
    if (required.isEmpty() || lines.isEmpty()) {
        return false;
    }
    for (const QString &line : lines) {
        const rules::TargetSpec target = rules::TargetSpec::parse(line);
        if (target.players != rules::TargetSpec::None || !target.unsupported.isEmpty()) {
            return false; // a player alternative, or a target line the parser can't fully read
        }
        const rules::ValidSelector selector = rules::ValidSelector::parse(line);
        if (!selector.unsupported.isEmpty()) {
            // `Wall.Bogus` still requires Wall, but the unreadable part could target anything: never "only Wall".
            return false;
        }
        const QStringList words = selector.requiredWords();
        for (const QString &word : required) {
            if (!words.contains(word)) {
                return false;
            }
        }
    }
    return true;
}

/// The refusal from the first supported static on a face-up permanent for which @p test returns true.
QString firstRefusal(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     const Server_Player *caster,
                     const Server_Card *targeting,
                     const std::function<bool(const Provider &)> &test)
{
    if (!game || !game->getAutomateCardEffects() || !targeting || !caster) {
        return {};
    }
    // The source of the spell or ability: the spell itself, or the permanent an ability token stands for.
    const Server_Card *source = targeting->isOfferedTrigger() ? targeting->getOfferedTriggerSource() : targeting;
    if (!source) {
        return {};
    }
    const bool isAbility = targeting->isOfferedTrigger();
    const bool isActivated = targeting->isOfferedAbility();
    const QList<Server_Player *> players = livePlayers(game);
    auto visitLine = [&](const rules::ScriptAbility &line, Server_Player *controller, const Server_Card *card,
                         const rules::CardFace *face, const EffectStaticSource *effect, bool onStack) -> bool {
        const rules::CantTargetStatic spec = rules::CantTargetStatic::parse(line);
        if (!spec.isSupported()) {
            return false;
        }
        if (spec.fromStack != onStack) {
            return false; // a stack-only static does not apply from the battlefield, and the reverse
        }
        if (spec.sourceIsSpell && isAbility) {
            return false; // `ValidSource$ Spell`: an ability's source is never the spell
        }
        if (isAbility ? (isActivated ? !spec.activated : !spec.triggered) : !spec.spell) {
            return false;
        }
        const bool casterControls = caster->getPlayerId() == controller->getPlayerId();
        if (!spec.activatorMatches(casterControls)) {
            return false;
        }
        if (spec.hasSource) {
            const rules::CardFacts facts = factsOf(library, source, casterControls, source == card, false, card);
            if (spec.source.matches(facts) != rules::Match::Yes) {
                return false;
            }
        }
        const Provider provider{controller, card, face, spec, effect};
        if (!test(provider)) {
            return false;
        }
        if (spec.condition.conditional) {
            rules::BoardView board =
                buildBoard(players, library, controller, card, anyTypeChangingStatic(players, library));
            board.yourTurn = game->getActivePlayer() == controller->getPlayerId();
            if (spec.condition.evaluate(spec.condition.measure(board, face->svars)) != rules::Match::Yes) {
                return false;
            }
        }
        return true;
    };
    auto visitCard = [&](Server_Player *controller, const Server_Card *card, const rules::CardFace *face) -> bool {
        for (const rules::ScriptAbility &line : face->statics) {
            if (visitLine(line, controller, card, face, nullptr, false)) {
                return true;
            }
        }
        return false;
    };
    if (BoardEvalCache *cache = activeEvalCache(game, library)) {
        ensureStaticIndex(*cache);
        for (const BoardEvalCache::StaticCardRef &ref : cache->cantTargetCards) {
            const rules::CardFace *face = faceOf(library, ref.card);
            if (face && visitCard(ref.player, ref.card, face)) {
                return effecthandlers::nameOf(ref.card);
            }
        }
    } else {
        for (Server_Player *controller : players) {
            for (const Server_Card *card : permanentsOf(controller)) {
                const rules::CardFace *face = (card->getFaceDown() || !exists(card)) ? nullptr : faceOf(library, card);
                if (face && visitCard(controller, card, face)) {
                    return effecthandlers::nameOf(card);
                }
            }
        }
    }
    // An Effect hosts its static in the command zone: the entry holds the line, the face its SVars and the cards it
    // remembered, so the same reader judges it (markRemembered reads the held set).
    for (const EffectStaticSource &entry : effectStaticSources(game, library)) {
        if (entry.controller && entry.card && entry.face &&
            visitLine(entry.ability, entry.controller, entry.card, entry.face, &entry, false)) {
            return effecthandlers::nameOf(entry.card);
        }
    }
    // The targeting spell's own statics while it is on the stack (EffectZone$ Stack): Dream Leash can't choose an
    // untapped permanent as its target as it is cast. The spell is its own source, so `Spell.Self` is the card itself.
    if (!isAbility && targeting->getZone() && targeting->getZone()->getName() == ZoneNames::STACK) {
        const rules::CardFace *face = faceOf(library, targeting);
        // The controller is only read for identity and for a condition's board, which the cast already fixed.
        Server_Player *controller = const_cast<Server_Player *>(caster);
        for (const rules::ScriptAbility &line : face ? face->statics : QList<rules::ScriptAbility>()) {
            if (visitLine(line, controller, targeting, face, nullptr, true)) {
                return effecthandlers::nameOf(targeting);
            }
        }
    }
    return {};
}

/// PLAYER-HEXPROOF: the card whose live static gives @p player a keyword for which @p test returns true; null when none
/// does. A line or condition the server can't read gives nothing.
const Server_Card *
playerKeywordHolder(Server_Game *game,
                    const rules::CardScriptLibrary &library,
                    const Server_Player *player,
                    const std::function<bool(const rules::PlayerKeywordStatic &, const Server_Card *)> &test)
{
    const QList<Server_Player *> players = livePlayers(game);
    // Whether the static @p ability, held by @p card of the player, applies now and passes the test.
    const auto holds = [&](const rules::ScriptAbility &ability, const Server_Card *card, const rules::CardFace *face,
                           Server_Player *controller) {
        if (controller->getPlayerId() != player->getPlayerId()) {
            return false;
        }
        const rules::PlayerKeywordStatic spec = rules::PlayerKeywordStatic::parse(ability);
        if (!spec.supported() || !test(spec, card)) {
            return false;
        }
        if (spec.condition.conditional) {
            if (!spec.condition.measurable(face->svars)) {
                return false;
            }
            rules::BoardView board =
                buildBoard(players, library, controller, card, anyTypeChangingStatic(players, library));
            board.yourTurn = game->getActivePlayer() == controller->getPlayerId();
            if (spec.condition.evaluate(spec.condition.measure(board, face->svars)) != rules::Match::Yes) {
                return false;
            }
        }
        return true;
    };
    const auto cardHolds = [&](const Server_Card *card, const rules::CardFace *face, Server_Player *controller) {
        return face && std::any_of(face->statics.cbegin(), face->statics.cend(), [&](const rules::ScriptAbility &line) {
                   return holds(line, card, face, controller);
               });
    };
    if (BoardEvalCache *cache = activeEvalCache(game, library)) {
        ensureStaticIndex(*cache);
        for (const BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
            if (ref.player->getPlayerId() == player->getPlayerId() &&
                cardHolds(ref.card, faceOf(library, ref.card), ref.player)) {
                return ref.card;
            }
        }
    } else {
        for (Server_Player *controller : players) {
            if (controller->getPlayerId() != player->getPlayerId()) {
                continue;
            }
            for (const Server_Card *card : permanentsOf(controller)) {
                const rules::CardFace *face = (card->getFaceDown() || !exists(card)) ? nullptr : faceOf(library, card);
                if (cardHolds(card, face, controller)) {
                    return card;
                }
            }
        }
    }
    for (const EffectStaticSource &entry : effectStaticSources(game, library)) {
        if (entry.card && entry.face && entry.controller &&
            holds(entry.ability, entry.card, entry.face, entry.controller)) {
            return entry.card;
        }
    }
    return nullptr;
}

/// Whether a protection @p spec, held by @p holder, gives its player covers @p source. @p playersOwn says that player
/// controls the source.
rules::Match playerStaticProtects(const rules::CardScriptLibrary &library,
                                  const rules::PlayerKeywordStatic &spec,
                                  const Server_Card *holder,
                                  const Server_Card *source,
                                  bool playersOwn)
{
    if (spec.everything) {
        return rules::Match::Yes;
    }
    QList<rules::ValidSelector> protections = spec.protections;
    if (spec.chosenTypeProtection && holder && !holder->getChosenType().trimmed().isEmpty()) {
        const rules::ValidSelector chosen = rules::ValidSelector::parse(holder->getChosenType().trimmed());
        if (chosen.unsupported.isEmpty()) {
            protections.append(chosen);
        }
    }
    if (protections.isEmpty()) {
        return rules::Match::No;
    }
    if (!source) {
        return rules::Match::Unknown;
    }
    const rules::CardFacts facts = factsOf(library, source, playersOwn, source == holder, false, holder);
    rules::Match result = rules::Match::No;
    for (const rules::ValidSelector &quality : std::as_const(protections)) {
        const rules::Match m = quality.matches(facts);
        if (m == rules::Match::Yes) {
            return m;
        }
        if (m == rules::Match::Unknown) {
            result = m;
        }
    }
    return result;
}

/// PLAYER-HEXPROOF: why @p player has hexproof, shroud or protection against @p targeting (cast by @p caster); empty
/// when nothing the server can read gives it. Unreadable keywords, qualities and conditions give nothing.
QString playerKeywordRefusal(Server_Game *game,
                             const rules::CardScriptLibrary &library,
                             const Server_Player *caster,
                             const Server_Card *targeting,
                             const Server_Player *player)
{
    if (!game || !game->getAutomateCardEffects() || !targeting || !caster || !player) {
        return {};
    }
    const Server_Card *source = targeting->isOfferedTrigger() ? targeting->getOfferedTriggerSource() : targeting;
    const bool opponent = caster->getPlayerId() != player->getPlayerId();
    // IGNORE-PROTECTION: an Effect lets the caster target this player as though it had no shroud / hexproof.
    const bool ignoreShroud = ignoresTargetProtection(game, library, caster, nullptr, player, false);
    const bool ignoreHexproof = ignoresTargetProtection(game, library, caster, nullptr, player, true);
    const Server_Card *holder = playerKeywordHolder(
        game, library, player, [&](const rules::PlayerKeywordStatic &spec, const Server_Card *card) {
            return (spec.shroud && !ignoreShroud) || (spec.hexproof && opponent && !ignoreHexproof) ||
                   (source && playerStaticProtects(library, spec, card, source, !opponent) == rules::Match::Yes);
        });
    if (holder) {
        return QStringLiteral("%1 gives that player protection").arg(effecthandlers::nameOf(holder));
    }
    if (source && playerProtectedFrom(game, library, player, source, caster->getPlayerId()) == rules::Match::Yes) {
        return QStringLiteral("that player has protection from %1 this turn").arg(effecthandlers::nameOf(source));
    }
    // A resolved Pump keeps its keyword on the player (card id -1) for its duration.
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.targetPlayerId != player->getPlayerId() || buff.targetCardId != -1 ||
            (buff.duration.tiedToSource() && !game->buffSourceHolds(buff))) {
            continue;
        }
        // "this turn" would be wrong for an until-your-next-turn buff, so the message follows the duration.
        const QString until = buff.duration.kind == Duration::Kind::EndOfTurn ? QStringLiteral("this turn")
                              : buff.duration.kind == Duration::Kind::UntilPlayerTurn
                                  ? QStringLiteral("until the next turn of player %1").arg(buff.duration.playerId)
                                  : QStringLiteral("for now");
        if (buff.addKeywords.contains(QString::fromLatin1(rules::kPlayerProtectionKeyword))) {
            return QStringLiteral("that player has protection from everything %1").arg(until);
        }
        // CR 702.18a shroud stops everyone; CR 702.11c hexproof only the opponents of its player.
        if (!ignoreShroud && buff.addKeywords.contains(QStringLiteral("Shroud"))) {
            return QStringLiteral("that player has shroud %1").arg(until);
        }
        if (opponent && !ignoreHexproof) {
            for (const QString &keyword : buff.addKeywords) {
                if (keyword == QLatin1String("Hexproof")) {
                    return QStringLiteral("that player has hexproof %1").arg(until);
                }
                // Hexproof from a quality: the source must match it (black spells against Hexproof:Black).
                if (!keyword.startsWith(QLatin1String("Hexproof:")) || !source) {
                    continue;
                }
                const QString quality = keyword.mid(9).section(QLatin1Char(':'), 0, 0).trimmed();
                const rules::ValidSelector selector = rules::keywordQualitySelector(quality);
                if (!selector.isSupported()) {
                    continue;
                }
                if (selector.matches(factsOf(library, source, false)) == rules::Match::Yes) {
                    return QStringLiteral("that player has hexproof from %1 %2").arg(quality, until);
                }
            }
        }
    }
    return {};
}

} // namespace

QString cantTargetCardRefusal(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              const Server_Player *caster,
                              const Server_Card *targeting,
                              const Server_Card *card)
{
    if (!card || !card->getZone()) {
        return {};
    }
    const QString zone = zoneWord(card->getZone()->getName());
    const int cardControllerId = card->getZone()->getPlayer()->getPlayerId();
    const QString by = firstRefusal(game, library, caster, targeting, [&](const Provider &p) {
        if (!p.spec.hasCard || !p.spec.zones.contains(zone)) {
            return false;
        }
        if (p.spec.hasSourceCanOnlyTarget && !targetsOnly(library, targeting, p.spec.sourceCanOnlyTarget)) {
            return false;
        }
        if (p.spec.anyCard) {
            return true;
        }
        rules::CardFacts facts = factsOf(library, card, cardControllerId == p.controller->getPlayerId(), card == p.card,
                                         p.card->getParentCard() == card, p.card);
        if (p.effect) {
            markRemembered(facts, *p.effect, card); // `Card.IsRemembered`: the hosting Effect's held set
        }
        return p.spec.card.matches(facts) == rules::Match::Yes;
    });
    return by.isEmpty() ? QString()
                        : QStringLiteral("%1 can't be targeted: %2 forbids it").arg(effecthandlers::nameOf(card), by);
}

QList<MustTargetRule> mustTargetRules(Server_Game *game,
                                      const rules::CardScriptLibrary &library,
                                      const Server_Player *caster,
                                      const Server_Card *targeting)
{
    QList<MustTargetRule> out;
    if (!game || !game->getAutomateCardEffects() || !targeting || !caster) {
        return out;
    }
    const bool isAbility = targeting->isOfferedTrigger();
    if (isAbility && !targeting->isOfferedAbility()) {
        return out; // a triggered ability is not named by the printed statics
    }
    if (!isAbility && targeting->getDestroyOnZoneChange()) {
        return out; // 707.10: a copy of a spell is not cast, so a Flagbearer doesn't bind its new targets
    }
    for (Server_Player *controller : livePlayers(game)) {
        for (const Server_Card *card : permanentsOf(controller)) {
            // 601.2c: targets are chosen as the spell is cast; a permanent that arrived after binds nothing.
            if (targeting->getStackStamp() != 0 && card->getTimestamp() > targeting->getStackStamp()) {
                continue;
            }
            const rules::CardFace *face = (card->getFaceDown() || !exists(card)) ? nullptr : faceOf(library, card);
            for (const rules::ScriptAbility &line : face ? face->statics : QList<rules::ScriptAbility>()) {
                const rules::MustTargetStatic spec = rules::MustTargetStatic::parse(line);
                if (!spec.isSupported() || (isAbility ? !spec.activated : !spec.spell) ||
                    !spec.bindsCaster(caster->getPlayerId() == controller->getPlayerId())) {
                    continue;
                }
                out.append({spec.card, card, controller->getPlayerId()});
            }
        }
    }
    return out;
}

bool mustTargetMatches(const rules::CardScriptLibrary &library, const MustTargetRule &rule, const Server_Card *card)
{
    if (!card || !card->getZone() || card->getZone()->getName() != ZoneNames::TABLE) {
        return false;
    }
    const bool yours = card->getZone()->getPlayer()->getPlayerId() == rule.controllerId;
    return rule.selector.matches(factsOf(library, card, yours, card == rule.host, false, rule.host)) ==
           rules::Match::Yes;
}

rules::Match playerProtectedFrom(Server_Game *game,
                                 const rules::CardScriptLibrary &library,
                                 const Server_Player *player,
                                 const Server_Card *source,
                                 int sourceControllerId)
{
    const bool playersOwn = sourceControllerId == player->getPlayerId();
    rules::Match result = rules::Match::No;
    // PLAYER-HEXPROOF: a permanent's `Affected$ You | AddKeyword$ Protection:...` (Runed Halo, Absolute Virtue).
    const auto protects = [&](const rules::PlayerKeywordStatic &spec, const Server_Card *card) {
        const rules::Match m = playerStaticProtects(library, spec, card, source, playersOwn);
        if (m == rules::Match::Unknown) {
            result = m;
        }
        return m == rules::Match::Yes;
    };
    if (playerKeywordHolder(game, library, player, protects)) {
        return rules::Match::Yes;
    }
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.targetPlayerId != player->getPlayerId() || buff.targetCardId != -1 ||
            (buff.duration.tiedToSource() && !game->buffSourceHolds(buff))) {
            continue;
        }
        for (const rules::ProtectionSpec &spec : rules::ProtectionSpec::allIn(buff.addKeywords)) {
            if (spec.everything) {
                continue;
            }
            const rules::Match m = source ? spec.matches(factsOf(library, source, playersOwn)) : rules::Match::Unknown;
            if (m == rules::Match::Yes) {
                return m;
            }
            if (m == rules::Match::Unknown) {
                result = m;
            }
        }
    }
    return result;
}

QString cantTargetPlayerRefusal(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const Server_Player *caster,
                                const Server_Card *targeting,
                                const Server_Player *player)
{
    const QString by = firstRefusal(game, library, caster, targeting, [&](const Provider &p) {
        return p.spec.playerMatches(player->getPlayerId() == p.controller->getPlayerId());
    });
    if (!by.isEmpty()) {
        return QStringLiteral("that player can't be targeted: %1 forbids it").arg(by);
    }
    const QString keyword = playerKeywordRefusal(game, library, caster, targeting, player);
    return keyword.isEmpty() ? QString() : QStringLiteral("that player can't be targeted: %1").arg(keyword);
}

SearchRestriction librarySearchRestriction(Server_Game *game,
                                           const rules::CardScriptLibrary &library,
                                           const Server_Player *searching,
                                           const Server_Player *owner,
                                           int causeControllerId)
{
    SearchRestriction result;
    if (!game || !game->getAutomateCardEffects() || !searching || !owner) {
        return result;
    }
    const auto read = [&](const rules::ScriptAbility &ability, const Server_Card *card, int controllerId) {
        const rules::LibrarySearchStatic spec = rules::LibrarySearchStatic::parse(ability);
        if (!spec.supported() || !spec.affects(controllerId == searching->getPlayerId())) {
            return;
        }
        if (spec.ignoreCost > 0 && game->ignoresEffect(searching->getPlayerId(), card)) {
            game->noteIgnoredEffectUsed(searching->getPlayerId(), card);
            return;
        }
        using Kind = rules::LibrarySearchStatic::Kind;
        if (spec.kind == Kind::TopFourOnly) {
            result.topOnly = card;
            result.topOnlyCount = rules::LibrarySearchStatic::topLimit;
        } else if (spec.kind == Kind::CantSearch ||
                   (searching->getPlayerId() == causeControllerId && searching == owner)) {
            result.cantSearch = card;
        }
    };
    const QList<Server_Player *> players = livePlayers(game);
    for (Server_Player *controller : players) {
        for (const Server_Card *card : permanentsOf(controller)) {
            const rules::CardFace *face = (card->getFaceDown() || !exists(card)) ? nullptr : faceOf(library, card);
            for (const rules::ScriptAbility &line : face ? face->statics : decltype(face->statics){}) {
                read(line, card, controller->getPlayerId());
            }
        }
    }
    for (const EffectStaticSource &entry : effectStaticSources(game, library)) {
        if (entry.card && entry.controller) {
            read(entry.ability, entry.card, entry.controller->getPlayerId());
        }
    }
    return result;
}

} // namespace serverrules
