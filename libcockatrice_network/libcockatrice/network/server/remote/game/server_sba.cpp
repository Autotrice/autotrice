#include "server_sba.h"

#include "effect_handler.h"
#include "server_cant_actions.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_enter_copy.h"
#include "server_etb_counters.h"
#include "server_eval_cache.h"
#include "server_exile_links.h"
#include "server_game.h"
#include "server_gap_recorder.h"
#include "server_keyword_statics.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_response_containers.h"
#include "server_rules_capabilities.h"
#include "server_rules_support.h"
#include "server_saga.h"
#include "undo_entries.h"

#include <QMap>
#include <algorithm>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <limits>
#include <utility>

namespace
{

/// Face-up cards on @p player's battlefield.
QList<const Server_Card *> faceUpPermanents(const Server_Player *player)
{
    QList<const Server_Card *> cards;
    if (const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE)) {
        for (const Server_Card *card : table->getCards()) {
            if (!card->getFaceDown() && serverrules::exists(card)) { // PHASING: skipped
                cards.append(card);
            }
        }
    }
    return cards;
}

/// True when any face-up permanent has a static of mode @p mode, or (with @p typeChanging) one that changes types and
/// isn't settled by its controller's devotion.
bool anyStatic(const QList<Server_Player *> &players,
               const rules::CardScriptLibrary &library,
               const QString &mode,
               bool typeChanging)
{
    const auto counts = [&](const rules::CardFace &face, const rules::ScriptAbility &ability, const Server_Card *source,
                            const Server_Player *controller) {
        return typeChanging
                   ? rules::changesTypes(ability) &&
                         !serverrules::typeSettledByDevotion(ability, face.svars, source, controller, players, library)
                   : ability.api == mode;
    };
    if (!players.isEmpty()) {
        if (serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(players.first()->getGame(), library)) {
            serverrules::ensureStaticIndex(*cache);
            for (const serverrules::BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
                const rules::CardFace *face = typeChanging ? ref.printedFace : serverrules::faceOf(library, ref.card);
                if (!face) {
                    continue;
                }
                for (const rules::ScriptAbility &ability : face->statics) {
                    if (counts(*face, ability, ref.card, ref.player)) {
                        return true;
                    }
                }
            }
            return false;
        }
    }
    for (const Server_Player *player : players) {
        for (const Server_Card *card : faceUpPermanents(player)) {
            const rules::CardFace *face =
                typeChanging ? serverrules::printedFaceOf(library, card) : serverrules::faceOf(library, card);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &ability : face->statics) {
                if (counts(*face, ability, card, player)) {
                    return true;
                }
            }
        }
    }
    return false;
}

/// Why @p card, an Aura with @p face controlled by @p you, is not attached to a legal host (CR 704.5m), or empty when
/// it is or the server can't tell. `K:Enchant:<selector>` judges a permanent host, `K:Enchant:Player`/`Opponent` a
/// player host (a Curse, attached through enchantedPlayerId rather than a parent card). @p isProtected is set when the
/// reason is the host's protection from the Aura.
QString auraHostIllegality(const rules::CardScriptLibrary &library,
                           const Server_Player *you,
                           const Server_Card *card,
                           const rules::CardFace &face,
                           const Server_Game *game,
                           bool &isProtected)
{
    isProtected = false;
    const Server_Card *host = card->getParentCard();
    const int enchantedPlayer = card->getEnchantedPlayerId();
    // GRAVE-HOST: an Aura enchanting a card in a graveyard (Animate Dead). Legal while that card is still the same
    // object there (its zone-change count too); a card that left and came back is not it (CR 400.7). Not once it was
    // attached to a permanent that has left: that permanent's card can have the recorded id (#4172).
    const Server_Card *graveHost = nullptr;
    if (!host && card->getEnchantedGraveCardId() >= 0 && !card->getHostLeftBattlefield()) {
        graveHost = serverrules::graveyardHostCard(game, card);
        if (!graveHost) {
            return QStringLiteral("is not attached to anything");
        }
    }
    if (!host && !graveHost && enchantedPlayer < 0) {
        return QStringLiteral("is not attached to anything");
    }
    // CR 704.5m / 303.4d: a host that gained protection from the Aura (Gods Willing on a Pacifism host) is illegal.
    // "This effect doesn't remove this Aura" (White Ward) is counted.
    if (host && protectedFrom(library, host, card, true) == rules::Match::Yes) {
        isProtected = true;
        return QStringLiteral("is attached to %1, which has protection from it").arg(effecthandlers::nameOf(host));
    }
    // The effective list: an Animate may have swapped or dropped the printed `Enchant:` (Animate Dead).
    rules::AttachSpec spec;
    for (const QString &keyword : serverrules::effectiveEnchantKeywords(game, card, &face)) {
        rules::AttachSpec::Enchant parsed;
        if (rules::AttachSpec::parseEnchant(keyword, parsed)) {
            spec.enchants.append(parsed);
        }
    }
    if (spec.enchants.isEmpty()) {
        return {}; // nothing readable says what it may enchant
    }
    bool unreadable = false;
    for (const rules::AttachSpec::Enchant &enchant : spec.enchants) {
        if (!enchant.isSupported()) {
            unreadable = true;
            continue;
        }
        if (host || graveHost) {
            if (enchant.playerTarget) {
                continue;
            }
            const Server_Card *h = host ? host : graveHost;
            const bool hostYours = h->getZone() && h->getZone()->getPlayer() == you;
            rules::CardFacts facts = serverrules::factsOf(library, h, hostYours, false, true, card, false);
            if (card->isRememberedKnown()) {
                // `Creature.IsRemembered` (Animate Dead's swapped enchant): the card the Aura remembers, by object.
                facts.rememberedKnown = true;
                facts.isRemembered = card->getRememberedCards().contains(const_cast<Server_Card *>(h));
            } else if (game) {
                // The Aura's other ability (Animate Dead's leaves-the-battlefield delayed trigger) keeps the creature
                // it returned remembered by object; the Enchant selector reads that set.
                for (const EffectStatic &entry : game->getEffectStatics()) {
                    if (!entry.remembers || !serverrules::isEffectSource(entry, card) ||
                        (entry.sourceZoneChanges >= 0 && entry.sourceZoneChanges != card->getZoneChanges()) ||
                        (entry.sourceSerial != 0 && entry.sourceSerial != card->getSerial())) {
                        continue;
                    }
                    facts.rememberedKnown = true;
                    for (const RememberedObject &object : entry.remembered) {
                        if (serverrules::isRememberedCard(object, h) &&
                            serverrules::rememberedObjectPresent(const_cast<Server_Game *>(game), object)) {
                            facts.isRemembered = true;
                            break;
                        }
                    }
                    if (facts.isRemembered) {
                        break;
                    }
                }
            }
            const rules::Match m = enchant.selector.matches(facts);
            if (m == rules::Match::Unknown) {
                unreadable = true;
            } else if (m == rules::Match::Yes) {
                return {};
            }
        } else {
            if (!enchant.playerTarget) {
                continue;
            }
            Server_CardZone *zone = card->getZone();
            const int controllerId = zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
            if (enchant.allowsPlayer(enchantedPlayer, controllerId)) {
                return {};
            }
        }
    }
    if (unreadable) {
        return {};
    }
    return (host || graveHost) ? QStringLiteral("is attached to %1, which it can't enchant")
                                     .arg(effecthandlers::nameOf(host ? host : graveHost))
                               : QStringLiteral("is attached to a player it can't enchant");
}

/// A bestowed Aura whose host leaves stays on the battlefield as a creature (CR 702.103f); a Bestow card that was
/// not bestowed is no Aura, so it never reaches the unattached-Aura check.
bool hasBestow(const rules::CardFace &face)
{
    for (const QString &keyword : face.keywords) {
        if (keyword.trimmed().startsWith(QLatin1String("Bestow"), Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

QString cardLabel(const Server_Card *card)
{
    return effecthandlers::nameOf(card);
}

/// Keywords (lower case, by prefix) that put counters on a card as it enters, replace how it enters, or change its
/// P/T by themselves, which the server does not model.
const QStringList &unmodelledPtKeywords()
{
    static const QStringList keywords{
        QStringLiteral("etbreplacement"), QStringLiteral("etbcounter"), QStringLiteral("modular"),
        QStringLiteral("graft"),          QStringLiteral("fabricate"),  QStringLiteral("bloodthirst"),
        QStringLiteral("riot"),           QStringLiteral("unleash"),    QStringLiteral("sunburst"),
        QStringLiteral("amplify"),        QStringLiteral("devour"),     QStringLiteral("ravenous"),
        QStringLiteral("mutate"),         QStringLiteral("level"),      QStringLiteral("reconfigure"),
    };
    return keywords;
}

/// Words in a script line that mean it copies something or sets P/T by an effect the server does not model.
const QStringList &unmodelledPtWords()
{
    static const QStringList words{QStringLiteral("clone"),    QStringLiteral("copy"),
                                   QStringLiteral("setpower"), QStringLiteral("settoughness"),
                                   QStringLiteral("animate"),  QStringLiteral("becomes")};
    return words;
}

bool mentionsUnmodelledPt(const QString &text)
{
    for (const QString &word : unmodelledPtWords()) {
        if (text.contains(word, Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}

bool abilityMentionsUnmodelledPt(const rules::ScriptAbility &ability)
{
    if (mentionsUnmodelledPt(ability.api)) {
        return true;
    }
    for (const auto &param : ability.params) {
        if (mentionsUnmodelledPt(param.first) || mentionsUnmodelledPt(param.second)) {
            return true;
        }
    }
    return false;
}

QString findingKey(const SbaFinding &finding)
{
    QStringList ids;
    for (int id : finding.cardIds) {
        ids.append(QString::number(id));
    }
    return QStringLiteral("%1:%2:%3").arg(int(finding.kind)).arg(finding.playerId).arg(ids.join(QLatin1Char(',')));
}

QString cardKey(int playerId, const Server_Card *card)
{
    return QStringLiteral("%1:%2:%3").arg(playerId).arg(card->getId()).arg(card->getPT());
}

/// SbaState::declined key of an Aura on a permanent that has protection from it: the Aura and what it is attached to.
QString protectedAuraKey(int playerId, const Server_Card *aura)
{
    const Server_Card *host = aura->getParentCard();
    const Server_CardZone *zone = host ? host->getZone() : nullptr;
    return QStringLiteral("aura:%1:%2:%3:%4")
        .arg(playerId)
        .arg(aura->getId())
        .arg(zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1)
        .arg(host ? host->getId() : -1);
}

/// The ids and values of @p card's counters named @p type.
QMap<int, int> countersOfType(const Server_Card *card, const QString &type)
{
    QMap<int, int> result;
    for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
        if (card->getCounterType(it.key()) == type) {
            result.insert(it.key(), it.value());
        }
    }
    return result;
}

int total(const QMap<int, int> &counters)
{
    int sum = 0;
    for (const int value : counters) {
        sum += value;
    }
    return sum;
}

QString cancelKey(int playerId, const Server_Card *card)
{
    return QStringLiteral("%1:%2:%3:%4")
        .arg(playerId)
        .arg(card->getId())
        .arg(total(countersOfType(card, QStringLiteral("+1/+1"))))
        .arg(total(countersOfType(card, QStringLiteral("-1/-1"))));
}

/// CR 704.5q: removes equal numbers of +1/+1 and -1/-1 counters, adding the undo steps to @p record. After an undo the
/// pair is left alone until its counts change. Returns the controller of the first card changed, or -1.
int cancelCounters(Server_Game *game,
                   const rules::CardScriptLibrary &library,
                   ResolveRecord &record,
                   GameEventStorage &ges,
                   bool afterUndo)
{
    Q_UNUSED(library);
    SbaState &state = game->getSbaState();
    int firstController = -1;
    QSet<QString> stillDeclined;
    for (int pass = 0; pass < 8; ++pass) {
        bool changed = false;
        for (Server_Player *player : serverrules::livePlayers(game)) {
            const int playerId = player->getPlayerId();
            Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
            if (!table) {
                continue;
            }
            for (Server_Card *card : table->getCards()) {
                if (card->getFaceDown() || !serverrules::exists(card)) {
                    continue;
                }
                int plus = 0;
                int minus = 0;
                for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
                    const QString type = card->getCounterType(it.key());
                    if (type == QLatin1String("+1/+1")) {
                        plus += it.value();
                    } else if (type == QLatin1String("-1/-1")) {
                        minus += it.value();
                    }
                }
                const int cancel = std::min(plus, minus);
                if (cancel <= 0) {
                    continue;
                }
                const QString key = cancelKey(playerId, card);
                if (afterUndo || state.declinedCancels.contains(key)) {
                    state.declinedCancels.insert(key);
                    stillDeclined.insert(key);
                    continue;
                }
                // CR 704.5q removes the counters as one event, so "whenever a counter is removed" sees each of them
                // (CR 603.2) while "one or more counters are removed" fires once for the card (CR 603.2c). The
                // removals are made silently and the triggers noted here.
                QStringList removedKinds;
                int removedTotal = 0;
                QList<QPair<QString, QPair<int, int>>> perCounter; // kind, (count before, taken)
                for (const QString &type : {QStringLiteral("+1/+1"), QStringLiteral("-1/-1")}) {
                    int left = cancel;
                    const QMap<int, int> counters = countersOfType(card, type);
                    for (auto it = counters.cbegin(); it != counters.cend() && left > 0; ++it) {
                        const int take = qMin(left, it.value());
                        QList<ResolveUndoStep> steps;
                        if (const int took =
                                effecthandlers::removeCounters(ges, player, table, card, it.key(), take, &steps, false);
                            took > 0) {
                            record.steps.append(steps);
                            perCounter.append({type, {it.value(), took}});
                            if (!removedKinds.contains(type)) {
                                removedKinds.append(type);
                            }
                            removedTotal += took;
                            left -= took;
                            changed = true;
                        }
                    }
                }
                if (removedTotal > 0 && game->getAutomateCardEffects() && !card->getFaceDown() &&
                    !card->isOfferedTrigger()) {
                    // The kinds are joined so a trigger naming either kind matches the one event.
                    game->noteCardEvent(rules::TriggerSpec::Event::CounterRemovedOnce, card, playerId, nullptr,
                                        QString(), removedKinds.join(QLatin1Char(',')), removedTotal);
                    for (const auto &entry : perCounter) {
                        for (int i = 1; i <= qMin(entry.second.second, 50); ++i) {
                            game->noteCardEvent(rules::TriggerSpec::Event::CounterRemoved, card, playerId, nullptr,
                                                QString(), entry.first, entry.second.first - i);
                        }
                    }
                }
                if (firstController < 0 && changed) {
                    firstController = playerId;
                }
            }
        }
        if (!changed) {
            break;
        }
    }
    state.declinedCancels = stillDeclined;
    return firstController;
}

/// CR 704.5i, 704.5v: face-up planeswalkers that had loyalty counters, and battles that had defense counters, last pass
/// and have none now.
QList<QPair<Server_Player *, Server_Card *>>
zeroLoyaltyWalkers(Server_Game *game, const rules::CardScriptLibrary &library, const SbaState &state)
{
    QList<QPair<Server_Player *, Server_Card *>> out;
    QList<QPair<Server_Player *, Server_Card *>> zeroed;
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    for (Server_Player *player : players) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            const auto seen = state.loyaltySeen.constFind(card->getSerial());
            if (seen == state.loyaltySeen.cend() || card->getFaceDown() || !serverrules::exists(card) ||
                serverrules::loyaltyCountersOn(card) > 0) {
                continue;
            }
            // CR 400.7: one that left and came back is a new object. Its loyalty may be waiting for the players.
            if (*seen == card->getZoneChanges() || entersWithNoLoyalty(game, library, player, card)) {
                zeroed.append({player, card});
            }
        }
    }
    if (zeroed.isEmpty() || anyStatic(players, library, {}, true)) {
        return out; // while a static changes types the card types are unreliable
    }
    for (const auto &entry : zeroed) {
        const rules::CardFacts facts = serverrules::factsOf(library, entry.second, true, false, false, nullptr, false);
        if (facts.types.contains(QStringLiteral("Planeswalker")) || facts.types.contains(QStringLiteral("Battle"))) {
            out.append(entry);
        }
    }
    return out;
}

/// One notice waiting to go out, and the finding it announces (empty key for a creature the server moved).
struct PendingNotice
{
    Event_GameLogNotice notice;
    int playerId = -1;
    QString key;
};

} // namespace

QList<SbaFinding> computeAdvisorySbas(Server_Game *game, const rules::CardScriptLibrary &library)
{
    QList<SbaFinding> findings;
    if (!game) {
        return findings;
    }
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    const bool typesMutable = anyStatic(players, library, {}, true);

    auto add = [&findings](SbaFinding finding) {
        if (!findings.contains(finding)) {
            findings.append(std::move(finding));
        }
    };

    for (const Server_Player *player : players) {
        const int playerId = player->getPlayerId();
        const QList<const Server_Card *> cards = faceUpPermanents(player);

        // Legend rule: group this player's face-up Legendary permanents by name, keeping table order.
        if (!typesMutable) {
            QStringList names;
            QMap<QString, QList<int>> byName;
            for (const Server_Card *card : cards) {
                const rules::CardFace *face = serverrules::printedFaceOf(library, card);
                if (!face) {
                    continue;
                }
                // CR 707.9: a copy's exceptions can take the Legendary supertype away or add it.
                QStringList types = face->types.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                card->getCopyMods().applyToTypes(types);
                if (!types.contains(QStringLiteral("Legendary"))) {
                    continue;
                }
                // An IgnoreLegendRule static (with its ValidCard$ and condition) exempts the permanents it covers.
                if (!serverrules::legendRuleApplies(card)) {
                    continue;
                }
                // NAME-IN-EFFECT: an Animate's Name$ or a copy's NewName$ groups the permanent under that name (two
                // legends that share only the new name clash); without one the face's name is the card's.
                const QString effectName = serverrules::nameInEffect(library, card);
                const QString name =
                    !effectName.isEmpty() ? effectName : (face->name.isEmpty() ? card->getName() : face->name);
                if (!byName.contains(name)) {
                    names.append(name);
                }
                byName[name].append(card->getId());
            }
            for (const QString &name : names) {
                const QList<int> ids = byName.value(name);
                if (ids.size() >= 2) {
                    add({SbaFinding::LegendRule, playerId, ids, 0,
                         QStringLiteral("legend rule: %1 permanents named %2; keep one").arg(ids.size()).arg(name)});
                }
            }
        }

        for (const Server_Card *card : cards) {
            if (game->getEnterPrompts().hasPendingTurnUp(card)) {
                continue; // T8-511: a question asked as it turned face up decides what it becomes (or attaches) first
            }
            const rules::CardFacts facts = serverrules::factsOf(library, card, true, false, false, nullptr, false);

            // Zero toughness, from the P/T the statics recompute (or a player) last set.
            if (!typesMutable && facts.types.contains(QStringLiteral("Creature"))) {
                int power = 0;
                int toughness = 0;
                if (rules::parsePT(card->getPT(), power, toughness) && toughness <= 0) {
                    add({SbaFinding::ZeroToughness,
                         playerId,
                         {card->getId()},
                         0,
                         QStringLiteral("%1 has toughness %2").arg(cardLabel(card)).arg(toughness)});
                }
            }

            // An Aura attached to nothing, or to a host its Enchant restriction doesn't allow (CR 704.5m). A Curse
            // on a player is attached there directly (enchantedPlayerId, not parentCard).
            if (!typesMutable && facts.types.contains(QStringLiteral("Aura"))) {
                if (const rules::CardFace *face = serverrules::faceOf(library, card)) {
                    bool isProtected = false;
                    const QString illegal = auraHostIllegality(library, player, card, *face, game, isProtected);
                    if (!illegal.isEmpty()) {
                        // amount 1: the server moves it. An Enchant line that doesn't fit is only reported.
                        add({SbaFinding::UnattachedAura,
                             playerId,
                             {card->getId()},
                             isProtected ? 1 : 0,
                             QStringLiteral("%1 %2").arg(cardLabel(card), illegal)});
                    }
                }
            }

            // A Saga that has reached its last chapter is sacrificed once nothing of it is on the stack.
            if (const rules::CardFace *printedSaga = serverrules::printedFaceOf(library, card);
                printedSaga && printedSaga->types.contains(QLatin1String("Saga"))) {
                if (const rules::CardFace *sagaFace = serverrules::faceOf(library, card)) {
                    if (const int chapters =
                            sagaChaptersAwaitingSacrifice(card, *sagaFace, const_cast<Server_Player *>(player))) {
                        add({SbaFinding::SagaFinished,
                             playerId,
                             {card->getId()},
                             chapters,
                             QStringLiteral("%1 has reached its last chapter; sacrifice it").arg(cardLabel(card))});
                    }
                }
            }

            // +1/+1 and -1/-1 counters cancel in pairs. Only counters registered by name count.
            int plus = 0;
            int minus = 0;
            for (auto it = card->getCounters().cbegin(); it != card->getCounters().cend(); ++it) {
                const QString type = card->getCounterType(it.key());
                if (type == QLatin1String("+1/+1")) {
                    plus += it.value();
                } else if (type == QLatin1String("-1/-1")) {
                    minus += it.value();
                }
            }
            const int cancel = std::min(plus, minus);
            if (cancel > 0) {
                add({SbaFinding::CounterCancel,
                     playerId,
                     {card->getId()},
                     cancel,
                     QStringLiteral("%1: remove %2 +1/+1 and %2 -1/-1 counters").arg(cardLabel(card)).arg(cancel)});
            }
        }
    }

    if (findings.size() > SBA_FINDING_CAP) {
        const int more = static_cast<int>(findings.size()) - SBA_FINDING_CAP;
        findings = findings.mid(0, SBA_FINDING_CAP);
        findings.append({SbaFinding::More, -1, {}, more, QStringLiteral("%1 more").arg(more)});
    }
    return findings;
}

QString ptUntrustedReason(const rules::CardScriptLibrary &library, const Server_Card *card, const SbaState &state)
{
    if (card->getFaceDown()) {
        return QStringLiteral("it is face down");
    }
    // #1212: a hand adjustment counts too. A typo must not bury a creature.
    if (card->getPtOverride() || card->hasManualPtDelta()) {
        return QStringLiteral("its power and toughness were set by hand");
    }
    const rules::CardFace *face = serverrules::faceOf(library, card);
    if (!face) {
        return QStringLiteral("the server has no script for it");
    }
    serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(library, card);
    const auto faceKey = qMakePair(face, card->getEtbReplacementApplied());
    QString cachedFaceReason;
    bool haveCachedFaceReason = false;
    if (cache) {
        if (const auto it = cache->ptFaceUntrusted.constFind(faceKey); it != cache->ptFaceUntrusted.cend()) {
            cachedFaceReason = *it;
            haveCachedFaceReason = true;
            if (cachedFaceReason == QLatin1String("__manual__")) {
                return QStringLiteral("the server does not fully cover this card");
            }
        }
    }
    if (!haveCachedFaceReason && (!face->copyFaceFrom.isEmpty() || !serverrules::faceFullyAutomated(*face))) {
        if (cache) {
            cache->ptFaceUntrusted.insert(faceKey, QStringLiteral("__manual__"));
        }
        return QStringLiteral("the server does not fully cover this card");
    }
    if (state.ptUncertain.contains(card->getSerial())) {
        return QStringLiteral("an effect on its power and toughness is not worked out by the server");
    }
    int power = 0;
    int toughness = 0;
    if (!rules::parsePT(face->pt, power, toughness) && !serverrules::basePtOf(library, card, power, toughness)) {
        return QStringLiteral("its printed power and toughness are not plain numbers");
    }
    if (haveCachedFaceReason) {
        return cachedFaceReason;
    }
    QString faceReason;
    // An enters-as-a-copy the server read and dealt with (applied, declined or nothing to copy) is modelled.
    const rules::EtbCopySpec etbCopy = rules::EtbCopySpec::parse(*face);
    const bool etbCopyDone = card->getEtbReplacementApplied() && etbCopy.isReadable();
    for (const QString &keyword : face->keywords) {
        const QString lower = keyword.trimmed().toLower();
        for (const QString &prefix : unmodelledPtKeywords()) {
            if (lower.startsWith(prefix)) {
                if (etbCopyDone && lower.startsWith(QLatin1String("etbreplacement:copy"))) {
                    continue;
                }
                // Extra counters for other permanents as they enter: nothing about this one's own power and toughness.
                if (rules::EtbOtherCounter::parse(keyword, face->svars).isValid()) {
                    continue;
                }
                // DEVOUR: a readable keyword the server asked about (answered, declined or nothing to sacrifice).
                if (card->getEtbReplacementApplied() && lower.startsWith(QLatin1String("devour")) &&
                    rules::EtbDevour::parse(keyword).isValid()) {
                    continue;
                }
                // RIOT: the counter-or-haste choice the server asked and applied as the card entered.
                if (card->getEtbReplacementApplied() &&
                    (lower == QLatin1String("riot") || lower == QLatin1String("unleash")) &&
                    rules::EtbChooseSpec::parse(*face).isReadable()) {
                    continue;
                }
                // AMPLIFY: expanded into the Reveal enter prompt, asked and applied as the card entered.
                if (card->getEtbReplacementApplied() && lower.startsWith(QLatin1String("amplify")) &&
                    rules::EtbDevour::parseFace(*face).reveal) {
                    continue;
                }
                faceReason = QStringLiteral("it has an ability the server does not apply (%1)")
                                 .arg(keyword.section(QLatin1Char(':'), 0, 0));
                break;
            }
        }
        if (!faceReason.isEmpty()) {
            break;
        }
    }
    // BACKUP: a readable Backup line the server runs is modelled; one it can't (an unreadable shape, an SVar Animate
    // can't grant, several lines) leaves the counters, possibly on itself, to the players, so its P/T is not trusted.
    if (faceReason.isEmpty()) {
        int readableBackups = 0;
        for (const QString &keyword : face->keywords) {
            if (!keyword.trimmed().startsWith(QLatin1String("Backup"), Qt::CaseInsensitive)) {
                continue;
            }
            const rules::EtbBackup backup = rules::EtbBackup::parse(keyword);
            if (!backup.isValid() || !rules::backupGrantProblems(backup.svar, face->svars).isEmpty()) {
                readableBackups = -1000; // one the server won't run
            } else {
                ++readableBackups;
            }
        }
        if (readableBackups < 0 || readableBackups > 1) {
            faceReason = QStringLiteral("it has an ability the server does not apply (Backup)");
        }
    }
    if (faceReason.isEmpty()) {
        const rules::EtbChooseSpec etbChoose = rules::EtbChooseSpec::parse(*face);
        const bool riotDone = card->getEtbReplacementApplied() && etbChoose.isReadable();
        bool suspicious = false;
        for (auto it = face->svars.cbegin(); it != face->svars.cend(); ++it) {
            if (etbCopyDone && it.key() == etbCopy.svar) {
                continue;
            }
            // RIOT: the haste branch (a permanent Animate granting only haste) the server applied on entering.
            if (riotDone && it.key() == rules::keywordSVar(u"RiotHaste")) {
                continue;
            }
            // A coin-flip form the server flipped for and applied as the card entered.
            if (riotDone && etbChoose.coinFlip && etbChoose.branchSvars.contains(it.key())) {
                continue;
            }
            suspicious = suspicious || mentionsUnmodelledPt(it.value());
        }
        for (const auto *list : {&face->abilities, &face->triggers, &face->statics, &face->replacements}) {
            for (const rules::ScriptAbility &ability : *list) {
                suspicious = suspicious || abilityMentionsUnmodelledPt(ability);
            }
        }
        if (suspicious) {
            faceReason =
                QStringLiteral("it can copy something or set power and toughness in a way the server does not apply");
        }
    }
    if (cache) {
        cache->ptFaceUntrusted.insert(faceKey, faceReason);
    }
    return faceReason;
}

/// A creature on a battlefield with marked damage, as the lethal-damage check reads it.
struct DamagedCreature
{
    Server_Player *controller;
    Server_Card *card;
    int damage;
    int toughness;
};

/// Face-up creatures with marked damage and a positive toughness the server can trust (ptUntrustedReason empty).
/// Empty while a static changes types, since the creature types are then unreliable.
QList<DamagedCreature> damagedCreatures(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        const SbaState &state,
                                        bool includeUndamaged)
{
    QList<DamagedCreature> out;
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    if (anyStatic(players, library, QString(), true)) {
        return out;
    }
    for (Server_Player *player : players) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            if (card->getFaceDown() || !serverrules::exists(card) || (card->getDamage() <= 0 && !includeUndamaged)) {
                continue;
            }
            if (!serverrules::factsOf(library, card, true, false, false, nullptr, false)
                     .types.contains(QStringLiteral("Creature"))) {
                continue;
            }
            int power = 0;
            int toughness = 0;
            if (!rules::parsePT(card->getPT(), power, toughness) || toughness <= 0 ||
                !ptUntrustedReason(library, card, state).isEmpty()) {
                continue;
            }
            out.append({player, card, card->getDamage(), toughness});
        }
    }
    return out;
}

/// Toughness stored in SbaState::damageSeen for a creature that has lethal damage but is indestructible, so the
/// lethal-damage check looks at it again once it stops being indestructible.
constexpr int kProtectedToughness = std::numeric_limits<int>::max();

/// A print of the newest resolve record: its kind, caster and Damage steps. Empty without a record.
QString recordPrint(const Server_Game *game)
{
    if (!game->hasResolveHistory()) {
        return QString();
    }
    const ResolveRecord &record = game->lastResolveRecord();
    QString print = QStringLiteral("%1:%2:%3:%4:%5")
                        .arg(record.kind)
                        .arg(record.casterPlayerId)
                        .arg(record.spellCardId)
                        .arg(record.steps.size())
                        .arg(record.turnHistoryEpoch);
    for (const ResolveUndoStep &step : record.steps) {
        if (step.kind == ResolveUndoStep::Damage) {
            print += QStringLiteral(";%1.%2.%3").arg(step.playerId).arg(step.cardId).arg(step.delta);
        }
    }
    return print;
}

/// Damage the newest resolve record marked on this creature (0 when the record is old or has none).
int damageInNewRecord(const Server_Game *game, const SbaState &state, const DamagedCreature &d)
{
    if (!game->hasResolveHistory() || recordPrint(game) == state.recordSeen) {
        return 0;
    }
    int sum = 0;
    for (const ResolveUndoStep &step : game->lastResolveRecord().steps) {
        if (step.kind == ResolveUndoStep::Damage && step.playerId == d.controller->getPlayerId() &&
            step.cardId == d.card->getId()) {
            sum += step.delta;
        }
    }
    return sum;
}

void runAdvisorySbas(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage &ges, bool afterUndo)
{
    if (!game || !game->getAutomateCardEffects() || !game->getGameStarted()) {
        return;
    }
    SbaState &state = game->getSbaState();
    // CHANGEZONE-DURATION: cards exiled "until this leaves the battlefield" return once their host has gone.
    // An undo restores the link and the card's original zone-change count; leave them alone until the next command.
    if (!afterUndo) {
        const int fxBefore = game->getEffectStatics().size();
        exilelinks::returnOrphaned(game, ges);
        exilelinks::followMelded(game, ges); // MELD: the other half follows a melded permanent that left
        if (game->getEffectStatics().size() != fxBefore) {
            serverrules::invalidateActiveEvalCache(game);
        }
    }
    const Server_Game::EndedEffectNotes notesBefore = game->endedEffectNotes();
    const std::shared_ptr<const EffectsBeforeDeaths> effectsBefore = game->effectsBeforeDeaths();

    // Zero toughness the server can trust moves first; moving one can change what the others see, so go again.
    ResolveRecord record;
    record.noSpell = true;
    record.beforeCapture = undoentries::recordBeforeForCapture(game);
    record.spellName = QStringLiteral("State-based actions");
    ResolveRecord *const previousSbaRecord = game->sbaRecord;
    game->sbaRecord = &record;
    const Server_Game::UndoStepsScope undoScope(game, &record.steps);
    struct Moved
    {
        int controllerId;
        int cardId;
        QString name;
        int toughness;
    };
    QList<Moved> moved;
    QList<Moved> movedWalkers; // CR 704.5i: planeswalkers with no loyalty left (toughness unused)
    QList<Moved> movedAuras; // #1179: Auras whose host left the battlefield, put into the graveyard (toughness unused)
    QMap<QString, QString> protectedAuras;   // "player:card" -> why, for an Aura moved off a protected permanent
    QMap<QString, QString> leftReasons;      // "player:card" -> why the server left it
    QSet<const Server_Card *> lethalHandled; // creatures the lethal-damage check dealt with in this run
    int lethalController = -1;
    int unbestowController = -1; // a stale bestowed mark ended on this player's permanent
    const int cancelController = cancelCounters(game, library, record, ges, afterUndo);
    if (cancelController >= 0) {
        serverrules::invalidateActiveEvalCache(game);
    }
    QList<SbaFinding> lastPassFindings;
    bool needFinalFindings = true;
    serverrules::BoardEvalScope evalScope(game, library);
    for (int pass = 0; pass < 8; ++pass) {
        QList<SbaFinding> passFindings;
        QList<QPair<Server_Player *, Server_Card *>> candidates;
        QMap<QString, int> toughnessOfCandidate;
        {
            passFindings = computeAdvisorySbas(game, library);
            lastPassFindings = passFindings;
            needFinalFindings = cancelController >= 0;
            for (const SbaFinding &finding : passFindings) {
                if (finding.kind != SbaFinding::ZeroToughness) {
                    continue;
                }
                auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(finding.playerId, nullptr));
                Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
                Server_Card *card = table ? table->getCard(finding.cardIds.value(0)) : nullptr;
                if (!card) {
                    continue;
                }
                const QString key = cardKey(finding.playerId, card);
                const QString local = QStringLiteral("%1:%2").arg(finding.playerId).arg(card->getId());
                if (afterUndo) {
                    state.declined.insert(key); // the player took this move back: leave it alone until its P/T changes
                    continue;
                }
                if (state.declined.contains(key) || leftReasons.contains(local)) {
                    continue;
                }
                const QString untrusted = ptUntrustedReason(library, card, state);
                if (!untrusted.isEmpty()) {
                    leftReasons.insert(local, untrusted);
                    continue;
                }
                int power = 0;
                int toughness = 0;
                rules::parsePT(card->getPT(), power, toughness);
                toughnessOfCandidate.insert(local, toughness);
                candidates.append({player, card});
            }
        }
        bool movedAny = false;
        bool zeroMoved = false;
        QList<creaturedamage::ZeroToughnessMove> zeroResults;
        if (!candidates.isEmpty()) {
            serverrules::invalidateActiveEvalCache(game);
            zeroResults = creaturedamage::moveZeroToughness(game, library, candidates, record, ges);
        }
        for (const creaturedamage::ZeroToughnessMove &result : zeroResults) {
            const QString local = QStringLiteral("%1:%2").arg(result.controllerId).arg(result.cardId);
            if (result.moved) {
                moved.append({result.controllerId, result.cardId, result.name, toughnessOfCandidate.value(local)});
                movedAny = true;
                zeroMoved = true;
                needFinalFindings = true;
            } else {
                leftReasons.insert(local, result.reason);
            }
        }
        // CR 704.5m, only for an Aura that fell off a permanent that left the battlefield (#1179) or whose host has
        // protection from it. One a player put on the battlefield by hand and hasn't attached yet keeps the notice: the
        // server can't tell it from one that is about to be attached. So does one on a permanent its Enchant line
        // doesn't fit (#4185): players attach by hand what the server couldn't (Animate Dead on the creature they
        // returned, a creature Aura on a land they treat as a creature).
        if (afterUndo) {
            for (const SbaFinding &finding : passFindings) {
                const Server_Card *card =
                    finding.kind == SbaFinding::UnattachedAura && finding.amount == 1
                        ? serverrules::tableCard(game, finding.playerId, finding.cardIds.value(0, -1))
                        : nullptr;
                if (card) {
                    state.declined.insert(protectedAuraKey(finding.playerId, card)); // the player took the move back
                    leftReasons.insert(QStringLiteral("%1:%2").arg(finding.playerId).arg(card->getId()),
                                       QStringLiteral("a player undid the move"));
                }
            }
        }
        QList<QPair<Server_Player *, Server_Card *>> auras;
        QList<creaturedamage::Damaged> lethal;
        if (!afterUndo) {
            const QList<SbaFinding> &auraFindings =
                zeroMoved ? (lastPassFindings = computeAdvisorySbas(game, library)) : passFindings;
            if (zeroMoved) {
                needFinalFindings = true;
            }
            for (const SbaFinding &finding : auraFindings) {
                if (finding.kind != SbaFinding::UnattachedAura) {
                    continue;
                }
                auto *player = qobject_cast<Server_Player *>(game->getPlayers().value(finding.playerId, nullptr));
                Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
                Server_Card *card = table ? table->getCard(finding.cardIds.value(0)) : nullptr;
                const rules::CardFace *face = card ? serverrules::faceOf(library, card) : nullptr;
                const QString local = QStringLiteral("%1:%2").arg(finding.playerId).arg(finding.cardIds.value(0));
                // KW-BESTOW (CR 702.103f): a bestowed Aura that isn't attached stops being bestowed: it is a creature
                // again (its face is the printed one) and stays on the battlefield.
                if (card && card->castAs().mode == CastMode::Bestow && card->getParentCard()) {
                    // The host is still there but can't be enchanted any more: unattach, and undo can put it back.
                    const Server_Card *host = card->getParentCard();
                    ResolveUndoStep step =
                        effecthandlers::handlerStep(QStringLiteral("Attach"), finding.playerId, card->getId());
                    step.data.insert(QStringLiteral("mode"), QStringLiteral("unattach"));
                    step.data.insert(QStringLiteral("bestowed"), true);
                    step.data.insert(QStringLiteral("beforePlayer"), host->getZone()->getPlayer()->getPlayerId());
                    step.data.insert(QStringLiteral("beforeCard"), host->getId());
                    player->unattachCard(ges, card);
                    record.steps.append(step);
                    movedAny = true;
                    needFinalFindings = true;
                    continue;
                }
                // A bestowed mark left on a permanent with nothing attached ends the same way (CR 702.103f); undo
                // puts the mark back (no host to re-attach to).
                if (card && card->castAs().mode == CastMode::Bestow && !card->getParentCard()) {
                    ResolveUndoStep step =
                        effecthandlers::handlerStep(QStringLiteral("Attach"), finding.playerId, card->getId());
                    step.data.insert(QStringLiteral("mode"), QStringLiteral("unattach"));
                    step.data.insert(QStringLiteral("bestowed"), true);
                    card->clearCastMode(CastMode::Bestow);
                    unbestowController = finding.playerId;
                    serverrules::invalidateActiveEvalCache(game);
                    record.steps.append(step);
                    movedAny = true;
                    needFinalFindings = true;
                    continue;
                }
                const bool isProtected =
                    card && finding.amount == 1 && !state.declined.contains(protectedAuraKey(finding.playerId, card));
                // CR 704.5m: a graveyard-host Aura whose recorded host is gone (left the graveyard, or left and came
                // back as a new object) is put into its owner's graveyard too.
                const bool graveHostGone = card && !card->getParentCard() && card->getEnchantedGraveCardId() >= 0 &&
                                           !serverrules::graveyardHostCard(game, card);
                if (!card || !face || !(card->getHostLeftBattlefield() || isProtected || graveHostGone) ||
                    hasBestow(*face) || leftReasons.contains(local)) {
                    continue;
                }
                if (isProtected) {
                    protectedAuras.insert(local, finding.reason);
                }
                auras.append({player, card});
            }
            // CR 704.5n: Equipment attached to a non-creature, or a Fortification attached to a non-land, becomes
            // unattached and stays on the battlefield. Skipped while a static may still change types.
            if (!anyStatic(serverrules::livePlayers(game), library, {}, true)) {
                for (Server_Player *owner : serverrules::livePlayers(game)) {
                    Server_CardZone *table = owner->getZones().value(ZoneNames::TABLE, nullptr);
                    for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
                        const Server_Card *host = card->getParentCard();
                        if (!host || card->getFaceDown() || !serverrules::exists(card) || !serverrules::exists(host) ||
                            card->castAs().mode == CastMode::Bestow) {
                            continue;
                        }
                        const rules::CardFacts own =
                            serverrules::factsOf(library, card, true, false, false, nullptr, false);
                        const rules::CardFacts hostFacts =
                            serverrules::factsOf(library, host, true, false, false, nullptr, false);
                        const bool badEquipment = own.types.contains(QStringLiteral("Equipment")) &&
                                                  !hostFacts.types.contains(QStringLiteral("Creature"));
                        const bool badFortification = own.types.contains(QStringLiteral("Fortification")) &&
                                                      !hostFacts.types.contains(QStringLiteral("Land"));
                        if (!badEquipment && !badFortification) {
                            continue;
                        }
                        ResolveUndoStep step =
                            effecthandlers::handlerStep(QStringLiteral("Attach"), owner->getPlayerId(), card->getId());
                        step.data.insert(QStringLiteral("mode"), QStringLiteral("unattach"));
                        step.data.insert(QStringLiteral("beforePlayer"), host->getZone()->getPlayer()->getPlayerId());
                        step.data.insert(QStringLiteral("beforeCard"), host->getId());
                        owner->unattachCard(ges, card);
                        record.steps.append(step);
                        movedAny = true;
                        needFinalFindings = true;
                        unbestowController = owner->getPlayerId();
                    }
                }
            }
            // Lethal damage: toughness dropped to the damage a creature already had marked (not damage set by hand).
            for (const DamagedCreature &d : damagedCreatures(game, library, state, false)) {
                const auto seen = state.damageSeen.constFind(d.card->getSerial());
                const creaturedamage::LethalLeft left = creaturedamage::lethalLeft(library, d.card, false, d.damage);
                if (seen == state.damageSeen.cend() || seen->zoneChanges != d.card->getZoneChanges() ||
                    lethalHandled.contains(d.card) || left.status != creaturedamage::LethalLeftStatus::Known ||
                    left.left > 0) {
                    continue;
                }
                // Already lethal last pass: the damage step handled it, unless indestructible left it standing
                // (recorded as kProtectedToughness). It is re-checked once that protection is gone (CR 704.5g).
                if (seen->toughness == kProtectedToughness ? serverrules::isIndestructible(library, d.card)
                                                           : d.damage >= seen->toughness) {
                    continue;
                }
                // Same damage as before (toughness dropped), or damage the server itself marked in this command.
                if (d.damage != seen->damage && d.damage - seen->damage != damageInNewRecord(game, state, d)) {
                    continue;
                }
                lethalHandled.insert(d.card);
                lethal.append({d.card, d.controller, 0, false});
            }
        }
        QList<QPair<Server_Player *, Server_Card *>> walkers;
        if (!afterUndo) {
            for (const auto &entry : zeroLoyaltyWalkers(game, library, state)) {
                const QString local =
                    QStringLiteral("%1:%2").arg(entry.first->getPlayerId()).arg(entry.second->getId());
                if (!leftReasons.contains(local)) {
                    walkers.append(entry);
                }
            }
        }
        if (!walkers.isEmpty()) {
            serverrules::invalidateActiveEvalCache(game);
            for (const creaturedamage::ZeroToughnessMove &result :
                 creaturedamage::moveZeroToughness(game, library, walkers, record, ges)) {
                const QString local = QStringLiteral("%1:%2").arg(result.controllerId).arg(result.cardId);
                if (result.moved) {
                    movedWalkers.append({result.controllerId, result.cardId, result.name, 0});
                    movedAny = true;
                    needFinalFindings = true;
                } else {
                    leftReasons.insert(local, result.reason);
                }
            }
        }
        if (!auras.isEmpty()) {
            serverrules::invalidateActiveEvalCache(game);
            for (const creaturedamage::ZeroToughnessMove &result :
                 creaturedamage::moveZeroToughness(game, library, auras, record, ges)) {
                const QString local = QStringLiteral("%1:%2").arg(result.controllerId).arg(result.cardId);
                if (result.moved) {
                    movedAuras.append({result.controllerId, result.cardId, result.name, 0});
                    movedAny = true;
                    needFinalFindings = true;
                } else {
                    leftReasons.insert(local, result.reason);
                }
            }
        }
        if (!lethal.isEmpty()) {
            serverrules::invalidateActiveEvalCache(game);
            const QList<QPair<int, int>> died =
                creaturedamage::applyLethal(game, library, lethal, record, ges, game->turn().getActivePlayer());
            if (!died.isEmpty()) {
                lethalController = died.first().first;
                movedAny = true;
                needFinalFindings = true;
            }
        }
        if (!movedAny) {
            break;
        }
        serverrules::invalidateActiveEvalCache(game);
        needFinalFindings = true;
        game->recomputeStatics(ges);
    }
    if (!record.steps.isEmpty()) {
        serverrules::invalidateActiveEvalCache(game);
        int diedController = -1;
        for (const ResolveUndoStep &step : std::as_const(record.steps)) {
            if (step.kind == ResolveUndoStep::LeaveBattlefield && !step.leftBattlefield.isEmpty()) {
                diedController = step.leftBattlefield.first().playerId;
                break;
            }
        }
        const int fallbackOwner = diedController >= 0       ? diedController
                                  : !moved.isEmpty()        ? moved.first().controllerId
                                  : !movedWalkers.isEmpty() ? movedWalkers.first().controllerId
                                  : !movedAuras.isEmpty()   ? movedAuras.first().controllerId
                                  : lethalController >= 0   ? lethalController
                                  : unbestowController >= 0 ? unbestowController
                                                            : cancelController;
        int owner = fallbackOwner;
        const undoentries::State &undo = game->undoState();
        const auto inGame = [game](int playerId) {
            const Server_AbstractPlayer *player = playerId >= 0 ? game->getPlayer(playerId) : nullptr;
            return player && !player->getConceded();
        };
        const bool command =
            undo.scopeDepth > 0 && undo.outerKind == undoentries::ScopeKind::Command && undo.outerActor >= 0;
        bool owned = false;
        if (command && undoentries::commandMadeResolve(game) && game->hasResolveHistory()) {
            // #3653: the command finished a resolve, so the deaths belong to the resolve's caster, not the answerer.
            const ResolveRecord &finished = game->lastResolveRecord();
            if (inGame(finished.casterPlayerId)) {
                owner = finished.casterPlayerId;
                owned = true;
            }
        }
        if (command && !owned && inGame(undo.outerActor)) {
            // #2863: a state-based action belongs to the player whose command is open, while they are still here.
            owner = undo.outerActor;
        }
        record.casterPlayerId = owner;
        // The deaths get their record only after the effects ended, so their notes are on the record before it.
        game->moveEndedEffectNotes(notesBefore, record);
        game->keepEndedEffects(record, *effectsBefore);
        record.undoBlockedBy = game->endedForGoodWith(record, effectsBefore->buffs, effectsBefore->effects);
        game->pushResolveRecord(record);
        game->offerTriggers(ges); // dies triggers of what just left
        needFinalFindings = true;
    } else {
        undoentries::discardRecordBefore(game, record.beforeCapture);
    }
    game->sbaRecord = previousSbaRecord;

    // Which cards the next pass may treat as a planeswalker that lost its loyalty.
    state.loyaltySeen.clear();
    for (Server_Player *player : serverrules::livePlayers(game)) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE, nullptr);
        for (const Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            if (!card->getCounters().isEmpty() && serverrules::loyaltyCountersOn(card) > 0) {
                state.loyaltySeen.insert(card->getSerial(), card->getZoneChanges());
            }
        }
    }

    // What the lethal-damage check will compare against next time: damage and toughness as they stand now.
    QList<SbaFinding> findings;
    {
        state.damageSeen.clear();
        for (const DamagedCreature &d : damagedCreatures(game, library, state, true)) {
            const creaturedamage::LethalLeft left = creaturedamage::lethalLeft(library, d.card, false, d.damage);
            const bool standing = left.status == creaturedamage::LethalLeftStatus::Known && left.left == 0 &&
                                  serverrules::isIndestructible(library, d.card);
            state.damageSeen.insert(d.card->getSerial(),
                                    {d.card->getZoneChanges(), d.damage, standing ? kProtectedToughness : d.toughness});
        }
        state.recordSeen = recordPrint(game);
        findings = needFinalFindings ? computeAdvisorySbas(game, library) : lastPassFindings;
    }
    QList<PendingNotice> notices;
    for (const Moved &m : moved) {
        PendingNotice pending;
        pending.playerId = m.controllerId;
        pending.notice.set_notice_type(Event_GameLogNotice::SBA_ZERO_TOUGHNESS);
        pending.notice.set_card_id(m.cardId);
        pending.notice.set_card_name(m.name.toStdString());
        pending.notice.set_zone_name(ZoneNames::TABLE);
        pending.notice.set_value(m.toughness);
        pending.notice.set_reason(
            QStringLiteral(
                "%1 had toughness %2 and was put into its owner's graveyard; undo the last resolve to take it back")
                .arg(m.name)
                .arg(m.toughness)
                .toStdString());
        notices.append(pending);
    }
    for (const Moved &m : movedWalkers) {
        PendingNotice pending;
        pending.playerId = m.controllerId;
        pending.notice.set_notice_type(Event_GameLogNotice::LOYALTY_ZERO);
        pending.notice.set_card_id(m.cardId);
        pending.notice.set_card_name(m.name.toStdString());
        pending.notice.set_zone_name(ZoneNames::TABLE);
        pending.notice.set_reason(
            QStringLiteral("%1 has no loyalty or defense counters left and was put into its owner's graveyard; "
                           "undo the last resolve to take it back")
                .arg(m.name)
                .toStdString());
        notices.append(pending);
    }
    for (const Moved &m : movedAuras) {
        PendingNotice pending;
        pending.playerId = m.controllerId;
        pending.notice.set_notice_type(Event_GameLogNotice::SBA_UNATTACHED_AURA);
        pending.notice.set_card_id(m.cardId);
        pending.notice.set_card_name(m.name.toStdString());
        pending.notice.set_zone_name(ZoneNames::TABLE);
        const QString why = protectedAuras.value(QStringLiteral("%1:%2").arg(m.controllerId).arg(m.cardId));
        pending.notice.set_reason(
            QStringLiteral("%1, and was put into its owner's graveyard; undo the last resolve to take it back")
                .arg(why.isEmpty()
                         ? QStringLiteral("%1 was attached to nothing after what it enchanted left the battlefield")
                               .arg(m.name)
                         : why)
                .toStdString());
        notices.append(pending);
    }
    QSet<QString> present;
    int omittedByCompute = 0;
    for (const SbaFinding &finding : findings) {
        if (finding.kind == SbaFinding::More) {
            omittedByCompute += finding.amount;
            continue;
        }
        if (finding.kind == SbaFinding::CounterCancel) {
            continue; // cancelled above (or the player undid it); no notice type, the players see the counters
        }
        const QString key = findingKey(finding);
        present.insert(key);
        if (state.notified.contains(key)) {
            continue;
        }
        const Server_Card *first = serverrules::tableCard(game, finding.playerId, finding.cardIds.value(0, -1));
        PendingNotice pending;
        pending.playerId = finding.playerId;
        pending.key = key;
        pending.notice.set_card_id(finding.cardIds.value(0, -1));
        pending.notice.set_card_name(first ? effecthandlers::nameOf(first).toStdString() : std::string());
        pending.notice.set_zone_name(ZoneNames::TABLE);
        QString reason = finding.reason;
        switch (finding.kind) {
            case SbaFinding::LegendRule:
                pending.notice.set_notice_type(Event_GameLogNotice::SBA_LEGEND_RULE);
                pending.notice.set_value(finding.cardIds.size());
                break;
            case SbaFinding::UnattachedAura: {
                pending.notice.set_notice_type(Event_GameLogNotice::SBA_UNATTACHED_AURA);
                const QString why =
                    leftReasons.value(QStringLiteral("%1:%2").arg(finding.playerId).arg(finding.cardIds.value(0, -1)));
                if (!why.isEmpty()) {
                    reason += QStringLiteral("; the server left it (%1)").arg(why);
                }
                break;
            }
            case SbaFinding::SagaFinished:
                pending.notice.set_notice_type(Event_GameLogNotice::SBA_SAGA_SACRIFICE);
                pending.notice.set_value(finding.amount);
                reason += QStringLiteral("; move it to the graveyard by hand");
                break;
            default: {
                pending.notice.set_notice_type(Event_GameLogNotice::SBA_ZERO_TOUGHNESS);
                int power = 0;
                int toughness = 0;
                if (first) {
                    rules::parsePT(first->getPT(), power, toughness);
                }
                pending.notice.set_value(toughness);
                const QString local = QStringLiteral("%1:%2").arg(finding.playerId).arg(finding.cardIds.value(0, -1));
                QString why = leftReasons.value(local);
                if (why.isEmpty() && first) {
                    why = state.declined.contains(cardKey(finding.playerId, first))
                              ? QStringLiteral("a player undid the move")
                              : ptUntrustedReason(library, first, state);
                }
                reason += QStringLiteral("; move it by hand%1")
                              .arg(why.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(why));
                break;
            }
        }
        pending.notice.set_reason(reason.toStdString());
        notices.append(pending);
    }

    // What was announced and is still true stays announced; what went away may be announced again if it returns.
    QSet<QString> notified;
    for (const QString &key : state.notified) {
        if (present.contains(key)) {
            notified.insert(key);
        }
    }
    const int sendCount = qMin(int(notices.size()), SBA_NOTICE_CAP);
    for (int i = 0; i < sendCount; ++i) {
        ges.enqueueGameEvent(notices[i].notice, notices[i].playerId);
        if (!notices[i].key.isEmpty()) {
            notified.insert(notices[i].key);
        }
    }
    const int left = int(notices.size()) - sendCount + omittedByCompute;
    if (left > 0) {
        // GAP-LOG-3: the cap is automation the players must finish by hand
        gaplog::noteResolveGap(game, QStringLiteral("sba:loop-cap"), QStringLiteral("State-based actions"), {}, {},
                               QStringLiteral("%1 left over").arg(left), QStringLiteral("sba"));
        Event_GameLogNotice more =
            effecthandlers::makeNotice(notices.size() > sendCount ? notices[sendCount].notice.notice_type()
                                                                  : Event_GameLogNotice::SBA_ZERO_TOUGHNESS,
                                       QString(),
                                       QStringLiteral("%1 more state-based action%2 to take by hand")
                                           .arg(left)
                                           .arg(left == 1 ? QString() : QStringLiteral("s")),
                                       left, -1);
        ges.enqueueGameEvent(more, -1);
    }
    state.notified = notified;

    // A declined creature stays declined only while it is still at zero toughness with the same P/T, and an Aura only
    // while it is on the same permanent, which has protection from it.
    QSet<QString> declined;
    for (const SbaFinding &finding : findings) {
        const bool isProtectedAura = finding.kind == SbaFinding::UnattachedAura && finding.amount == 1;
        if (finding.kind != SbaFinding::ZeroToughness && !isProtectedAura) {
            continue;
        }
        if (const Server_Card *card = serverrules::tableCard(game, finding.playerId, finding.cardIds.value(0, -1))) {
            const QString key =
                isProtectedAura ? protectedAuraKey(finding.playerId, card) : cardKey(finding.playerId, card);
            if (state.declined.contains(key)) {
                declined.insert(key);
            }
        }
    }
    state.declined = declined;
}
