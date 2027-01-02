#include "server_keyword_statics.h"

#include "effect_handler.h"
#include "server_buff_store.h"
#include "server_cant_target.h"
#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_cast_preview.h"
#include "server_combat.h"
#include "server_combat_restrictions.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_lost_abilities.h"
#include "server_mana.h"
#include "server_play_permissions.h"
#include "server_player.h"
#include "server_rules_support.h"
#include "server_top_card_statics.h"
#include "server_turn_service.h"

#include <QPair>
#include <QSet>
#include <algorithm>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/event_card_effects_changed.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/link_specs/keyword_statics_link_spec.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/parsed_specs.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/protection_spec.h>
#include <libcockatrice/rules/rules_primitives.h>
#include <libcockatrice/rules/spell_ability_selector.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <optional>

namespace
{
/// Marker keyword (never matches a real one) saying a lose-all-abilities static may have removed a protection.
constexpr const char *kProtectionMayBeLostKeyword = "Protection:LoseAllAbilitiesMarker";

struct CachedKeywordGrantEntry
{
    const Server_Player *player = nullptr;
    const Server_Card *source = nullptr;
    const rules::CardFace *face = nullptr;
    rules::ScriptAbility ability;
    int effectIndex = -1;
    bool uncertain = false;
    quint64 timestamp = 0;
    std::shared_ptr<const rules::KeywordGrant> grant;
    QStringList selectorReads;
    QStringList gateReads;
    bool reader = false;
    bool onlySelf = false;
    bool onlyAttached = false;
    bool allLiteral = false;
};

struct CachedKeywordGrants
{
    QList<serverrules::EffectStaticSource> effectSources;
    QList<CachedKeywordGrantEntry> entries;
    QStringList allNamed;
    bool anyReader = false;
};

/// CR 122.1b: a keyword counter on a permanent gives it that keyword.
void addCounterKeywords(const Server_Card *card, QStringList &keywords)
{
    static const QHash<QString, QString> byCounter = {{"flying", "Flying"},
                                                      {"first strike", "First Strike"},
                                                      {"double strike", "Double Strike"},
                                                      {"deathtouch", "Deathtouch"},
                                                      {"decayed", "Decayed"},
                                                      {"exalted", "Exalted"},
                                                      {"haste", "Haste"},
                                                      {"hexproof", "Hexproof"},
                                                      {"indestructible", "Indestructible"},
                                                      {"lifelink", "Lifelink"},
                                                      {"menace", "Menace"},
                                                      {"reach", "Reach"},
                                                      {"shadow", "Shadow"},
                                                      {"trample", "Trample"},
                                                      {"vigilance", "Vigilance"}};
    const Server_CardZone *zone = card->getZone();
    if (!zone || zone->getName() != ZoneNames::TABLE) {
        return;
    }
    for (const QString &type : card->getCounterTypes()) {
        if (const QString keyword = byCounter.value(type); !keyword.isEmpty() && !keywords.contains(keyword)) {
            keywords.append(keyword);
        }
    }
}

thread_local int keywordWalkDepth = 0;

struct KeywordWalkGuard
{
    serverrules::SettledWalkBit settled{serverrules::kKeywordWalkBit};

    KeywordWalkGuard()
    {
        ++keywordWalkDepth;
    }
    ~KeywordWalkGuard()
    {
        --keywordWalkDepth;
    }
    KeywordWalkGuard(const KeywordWalkGuard &) = delete;
    KeywordWalkGuard &operator=(const KeywordWalkGuard &) = delete;
};

/// Whether keyword @p have (as written after `K:`, e.g. `Protection:Card.Red`) answers a `withX` test for @p name.
bool keywordIs(const QString &have, const QString &name)
{
    const QString t = have.trimmed();
    return t == name || t.startsWith(name + QLatin1Char(':')) || t.startsWith(name + QLatin1Char(' '));
}

bool anyKeywordIs(const QStringList &list, const QString &name)
{
    for (const QString &k : list) {
        if (keywordIs(k, name)) {
            return true;
        }
    }
    return false;
}

/// The keyword names a gate's IsPresent$ selectors read.
QStringList gateKeywordsRead(const rules::StaticCondition &condition)
{
    QStringList names;
    if (condition.conditional && condition.hasPresence) {
        names = condition.presentSelector.keywordsRead();
    }
    if (condition.secondPresence) {
        for (const QString &name : gateKeywordsRead(*condition.secondPresence)) {
            if (!names.contains(name)) {
                names.append(name);
            }
        }
    }
    return names;
}

/// Whether anything but a keyword static puts @p name on, or takes it off, some battlefield permanent: an
/// until-end-of-turn grant or loss, a copy's exception, a counter, suspend's haste, suspect's menace.
bool otherSourceOf(Server_Game *game, const QString &name)
{
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (anyKeywordIs(buff.addKeywords, name) || anyKeywordIs(buff.controllerTurnKeywords, name) ||
            anyKeywordIs(buff.removeKeywords, name)) {
            return true;
        }
    }
    for (const Server_Player *player : serverrules::livePlayers(game)) {
        for (const Server_Card *card : serverrules::permanentsOf(player)) {
            QStringList list = card->getCopyMods().addKeywords;
            addCounterKeywords(card, list);
            if (card->isSuspected()) {
                list.append(QStringLiteral("Menace"));
            }
            if (card->getSuspendCastBy() >= 0 || card->hasEnterHaste()) {
                list.append(QStringLiteral("Haste"));
            }
            if (anyKeywordIs(list, name)) {
                return true;
            }
        }
    }
    return false;
}

/// The keywords @p buff grants now: the plain ones, plus the `Condition$ PlayerTurn` ones on their controller's turn.
QStringList turnGatedKeywords(const Server_Game *game, const EndOfTurnBuff &buff)
{
    QStringList keywords = buff.addKeywords;
    if (game->turn().getActivePlayer() == buff.targetPlayerId) {
        for (const QString &keyword : buff.controllerTurnKeywords) {
            if (!keywords.contains(keyword)) {
                keywords.append(keyword);
            }
        }
    }
    return keywords;
}

/// The keywords @p card has before the keyword statics that read keywords: printed, until-end-of-turn grants and
/// @p granted (copy exceptions, counters, suspend and the statics that read none), less what a Debuff took away.
QStringList keywordsSoFar(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *card,
                          const QStringList &granted,
                          const AbilityLoss &loss)
{
    QStringList list;
    if (loss.kind == AbilityLossKind::None && card->getFaceDown()) {
        list = faceDownBaseKeywords(card); // CR 708.2a: never the hidden face's keywords
    } else if (loss.kind == AbilityLossKind::None) {
        if (const rules::CardFace *swapped = serverrules::swappedTextBoxFaceOf(game, card)) {
            list = swapped->keywords; // The exchanged text box's keywords
        } else if (const serverrules::FaceChoice chosen = serverrules::chooseFace(library, card); chosen.script) {
            list = chosen.script->faces[qMax(0, chosen.face)].keywords;
        }
    }
    const int playerId = card->getZone()->getPlayer()->getPlayerId();
    if (loss.kind == AbilityLossKind::None) {
        for (const QStringList &more : {game->buffs().eotKeywordsOf(playerId, card->getId()), granted}) {
            for (const QString &keyword : more) {
                if (!list.contains(keyword)) {
                    list.append(keyword);
                }
            }
        }
    } else {
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            if (buff.targetPlayerId != playerId || buff.targetCardId != card->getId()) {
                continue;
            }
            const QStringList buffKeywords = turnGatedKeywords(game, buff);
            if (buffKeywords.isEmpty()) {
                continue;
            }
            // A keyword granted by the same Animate line that removed the abilities is one effect: the removal
            // applies first, the grant after it.
            if (grantedSurvives(loss, buff.timestamp, buff.removeAllAbilities) == GrantedSurvival::Survives) {
                for (const QString &keyword : buffKeywords) {
                    if (!list.contains(keyword)) {
                        list.append(keyword);
                    }
                }
            }
        }
        for (const QString &keyword : granted) {
            if (!list.contains(keyword)) {
                list.append(keyword);
            }
        }
    }
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == card->getId()) {
            for (const QString &lost : buff.removeKeywords) {
                list.removeIf([&lost](const QString &keyword) { return rules::keywordRemovalMatches(lost, keyword); });
            }
        }
    }
    return list;
}

/// The keywords @p line gives for the written @p keyword. `Protection:Card.ChosenColor` and
/// `Protection:...ChosenType` read the grantor's choice now; `Landwalk:ChosenType` and `Landwalk:YourBasic` expand to
/// concrete `Landwalk:<type>` entries; `Ward:<SVar>` evaluates the grantor's CountExpr. Unresolved choices or
/// undecidable boards fall back to the unknown marker or set @p unknown so callers leave them to the players.
QStringList grantedKeywordsFor(const rules::CardScriptLibrary &library,
                               const QList<Server_Player *> &players,
                               const ContinuousStatic &line,
                               const QString &keyword,
                               bool &unknown,
                               std::optional<bool> &typesMutable)
{
    const QString unknownProtection = QString::fromLatin1(rules::kProtectionUnknownKeyword);
    const bool ownPermanentLine =
        !line.effect && line.source && serverrules::textBoxFaceOf(library, line.source) == line.face;

    if (rules::isChosenColorProtection(keyword)) {
        if (!ownPermanentLine) {
            return {unknownProtection};
        }
        const QStringList &colors = rules::wubrgLowerNames();
        const QString chosen = line.source->getChosenColor().trimmed().toLower();
        if (!colors.contains(chosen)) {
            return {unknownProtection};
        }
        // "This effect doesn't remove ..." (Pentarch Ward) stays on the resolved keyword.
        const QString exceptions = keyword.section(QLatin1Char(':'), 3);
        if (exceptions.isEmpty()) {
            return {QStringLiteral("Protection from ") + chosen};
        }
        return {
            QStringLiteral("Protection:Card.%1:%2:%3").arg(chosen.at(0).toUpper() + chosen.mid(1), chosen, exceptions)};
    }
    if (line.ability && line.face && rules::isOwnChosenValueProtection(*line.ability, keyword, line.face->svars)) {
        if (!ownPermanentLine) {
            return {unknownProtection};
        }
        const QString resolved = rules::resolveChosenValueProtection(keyword, line.source->getChosenParity(),
                                                                     line.source->getChosenNumber());
        return {resolved.isEmpty() ? unknownProtection : resolved};
    }
    if (rules::isChosenTypeProtection(keyword)) {
        if (!ownPermanentLine) {
            return {unknownProtection};
        }
        const QString resolved = rules::resolveChosenTypeProtection(keyword, line.source->getChosenType());
        return {resolved.isEmpty() ? unknownProtection : resolved};
    }
    if (rules::isChosenPlayerProtection(keyword)) {
        const int chosen = ownPermanentLine ? line.source->getChosenPlayerId() : -1;
        return {chosen >= 0 ? rules::playerProtectionKeyword(chosen) : unknownProtection};
    }
    if (rules::isChosenTypeLandwalk(keyword)) {
        if (ownPermanentLine) {
            const QString chosen = line.source->getChosenType().trimmed();
            if (!chosen.isEmpty()) {
                return {QStringLiteral("Landwalk:") + chosen};
            }
        }
        unknown = true;
        return {keyword};
    }
    if (rules::isYourBasicLandwalk(keyword)) {
        if (!typesMutable) {
            typesMutable = serverrules::anyTypeChangingStatic(players, library);
        }
        if (*typesMutable) {
            unknown = true;
            return {keyword};
        }
        static const QStringList basics = {QStringLiteral("Plains"), QStringLiteral("Island"), QStringLiteral("Swamp"),
                                           QStringLiteral("Mountain"), QStringLiteral("Forest")};
        QStringList found;
        bool untyped = false;
        for (const Server_Card *perm : serverrules::permanentsOf(line.player)) {
            if (perm->getFaceDown() || !serverrules::exists(perm)) {
                continue;
            }
            const rules::CardFacts facts = serverrules::factsOf(library, perm, true, false);
            if (!facts.typesKnown) {
                untyped = true;
                continue;
            }
            if (!facts.types.contains(QStringLiteral("Land"))) {
                continue;
            }
            for (const QString &basic : basics) {
                if (facts.types.contains(basic) && !found.contains(basic)) {
                    found.append(basic);
                }
            }
        }
        QStringList out;
        for (const QString &basic : found) {
            out.append(QStringLiteral("Landwalk:") + basic);
        }
        if (untyped && found.size() < basics.size()) {
            unknown = true;
            out.append(keyword);
        }
        return out;
    }
    if (line.ability && rules::isDefinedManaValueProtection(*line.ability, keyword)) {
        // Protection from each mana value among the permanents KeywordDefined$ names now.
        const rules::ValidSelector defined =
            rules::ValidSelector::parse(rules::KeywordStaticsLinkSpec(*line.ability).keywordDefined().trimmed());
        QList<int> values;
        bool unread = false;
        for (const Server_Player *player : players) {
            for (const Server_Card *perm : serverrules::permanentsOf(player)) {
                const rules::CardFacts facts =
                    serverrules::factsOf(library, perm, player == line.player, perm == line.source, false, line.source);
                const rules::Match match = defined.matches(facts);
                if (match == rules::Match::Yes && facts.cmcKnown) {
                    if (!values.contains(facts.cmc)) {
                        values.append(facts.cmc);
                    }
                } else if (match != rules::Match::No) {
                    unread = true;
                }
            }
        }
        std::sort(values.begin(), values.end());
        QStringList out;
        for (const int value : values) {
            out.append(QStringLiteral("Protection:Card.cmcEQ") + QString::number(value));
        }
        if (unread) {
            unknown = true;
            out.append(unknownProtection);
        }
        return out;
    }
    QString varName;
    if (rules::isVariableWard(keyword, line.face->svars, &varName)) {
        if (!ownPermanentLine) {
            unknown = true;
            return {keyword};
        }
        if (!typesMutable) {
            typesMutable = serverrules::anyTypeChangingStatic(players, library);
        }
        const std::shared_ptr<const rules::BoardView> board =
            serverrules::buildBoardShared(players, library, line.player, line.source, *typesMutable);
        const std::optional<int> amount = rules::CountExpr::parseAmount(varName, line.face->svars).evaluate(*board);
        if (!amount.has_value()) {
            unknown = true;
            return {keyword};
        }
        return {QStringLiteral("Ward:") + QString::number(qMax(0, *amount))};
    }
    return {keyword};
}

/// The qualities of the protections @p attached grants with an exception for itself ("Enchanted creature has protection
/// from white. This effect doesn't remove White Ward."), as ProtectionSpec::quality spells them.
QStringList selfExemptQualities(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *attached)
{
    QStringList out;
    const rules::CardFace *face = attached->getFaceDown() ? nullptr : serverrules::faceOf(library, attached);
    const Server_CardZone *zone = attached->getZone();
    const auto *controller = zone ? qobject_cast<const Server_Player *>(zone->getPlayer()) : nullptr;
    if (!face || !controller || !serverrules::exists(attached)) {
        return out;
    }
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    std::optional<bool> typesMutable;
    for (const rules::ScriptAbility &ability : liveStaticsOf(attached, *face)) {
        if (!rules::KeywordStaticsLinkSpec(ability).hasAddKeyword()) {
            continue;
        }
        const ContinuousStatic line{controller, attached, face, &ability, nullptr, false, attached->getTimestamp()};
        for (const QString &keyword : rules::cachedKeywordGrant(*face, ability, true)->keywords) {
            if (!rules::ProtectionSpec::parse(keyword).hostException) {
                continue;
            }
            bool unknown = false;
            for (const QString &given : grantedKeywordsFor(library, players, line, keyword, unknown, typesMutable)) {
                out.append(rules::ProtectionSpec::parse(given).quality);
            }
        }
    }
    return out;
}

QStringList printedKeywordsOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (card->getFaceDown()) {
        return {}; // CR 708.2a: no abilities of its own; the hidden face is never read
    }
    const Server_CardZone *zone = card->getZone();
    Server_Game *game = zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr;
    if (const rules::CardFace *swapped = serverrules::swappedTextBoxFaceOf(game, card)) {
        return swapped->keywords;
    }
    if (const rules::CardFace *face = serverrules::printedFaceOf(library, card)) {
        return face->keywords;
    }
    return {};
}

bool anyProtection(const QStringList &keywords)
{
    for (const QString &keyword : keywords) {
        if (keyword.startsWith(QLatin1String("Protection"))) {
            return true;
        }
    }
    return false;
}

} // namespace

/// Whether a card in one of the grant's SharedKeywordsZone$ zones matches its SharedRestrictions$ and
/// has @p keyword (Cairn Wanderer: "as long as a creature card with flying is in a graveyard"). Unknown when a card
/// that might match can't be judged (face down, an ability-loss effect that may remove its keywords).
rules::Match sharedKeywordAmong(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const QStringList &sharedZones,
                                const rules::ValidSelector &restrictions,
                                const Server_Player *you,
                                const Server_Card *source,
                                const QString &keyword,
                                const QList<Server_Card *> *remembered,
                                QStringList *landwalks)
{
    const QString name = keyword.section(QLatin1Char(':'), 0, 0).trimmed();
    // A bare `Landwalk` is every landwalk keyword of the matching cards, each carrying its own land selector.
    const bool collectLandwalks = landwalks && keyword.trimmed() == QLatin1String("Landwalk");
    bool found = false;
    bool unknown = false;
    for (const Server_Player *player : serverrules::livePlayers(game)) {
        for (const QString &zoneWord : sharedZones) {
            // The rules side lets a library through only when the restriction names one
            // card (the triggering one or a remembered one).
            const QString zoneName = rules::forgeZoneToServerZoneIn(
                zoneWord, {"Battlefield", "Graveyard", "Exile", "Command", "Stack", "Hand", "Library"});
            if (zoneName.isEmpty()) {
                unknown = true; // a zone the server doesn't read
                continue;
            }
            const Server_CardZone *zone = player->getZones().value(zoneName);
            if (!zone) {
                continue;
            }
            for (const Server_Card *card : zone->getCards()) {
                const bool mine = zone->getPlayer() == you;
                rules::CardFacts facts = serverrules::factsOf(library, card, mine, card == source,
                                                              source && source->getParentCard() == card, source);
                if (zoneName != ZoneNames::TABLE) {
                    facts.ownerKnown = true; // a card off the battlefield is in its owner's zone
                    facts.youOwn = mine;
                    facts.offBattlefield = true;
                    // Imprint link: a card the source imprinted and that is in exile was exiled with it
                    // (Death-Mask Duplicant's `Card.IsImprinted+ExiledWithSource`).
                    if (zoneName == ZoneNames::EXILE && facts.imprintedKnown && facts.isImprinted) {
                        facts.exiledWithSourceKnown = true;
                        facts.exiledWithSource = true;
                    }
                }
                if (remembered) {
                    facts.rememberedKnown = true;
                    facts.isRemembered = remembered->contains(const_cast<Server_Card *>(card));
                }
                const rules::Match match = restrictions.matches(facts);
                if (match == rules::Match::No) {
                    continue;
                }
                // A face-down or phased-out card is judged only when the restriction might pick it.
                if (card->getFaceDown() || !serverrules::exists(card)) {
                    unknown = true;
                    continue;
                }
                const AbilityLoss loss = abilityLossOf(game, library, card);
                if (match == rules::Match::Unknown || loss.kind != AbilityLossKind::None) {
                    unknown = true;
                    continue;
                }
                QStringList keywords = printedKeywordsOf(library, card);
                for (const QString &have : card->getCopyMods().addKeywords) {
                    if (!keywords.contains(have)) {
                        keywords.append(have);
                    }
                }
                addCounterKeywords(card, keywords);
                if (zone->getPlayer()) {
                    for (const QString &have :
                         game->buffs().eotKeywordsOf(zone->getPlayer()->getPlayerId(), card->getId())) {
                        if (!keywords.contains(have)) {
                            keywords.append(have);
                        }
                    }
                }
                for (const QString &have : keywords) {
                    if (!keywordIs(have, name)) {
                        continue;
                    }
                    if (!collectLandwalks) {
                        return rules::Match::Yes;
                    }
                    if (have.trimmed() == name) {
                        continue; // a bare `Landwalk` names no land: nothing to carry
                    }
                    found = true;
                    if (!landwalks->contains(have.trimmed())) {
                        landwalks->append(have.trimmed());
                    }
                }
            }
        }
    }
    if (found && !unknown) {
        return rules::Match::Yes;
    }
    // An unreadable card may carry further landwalks: the caller keeps those found and marks the result unknown.
    return unknown ? rules::Match::Unknown : rules::Match::No;
}

namespace
{

rules::Match sharedKeywordMatch(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const ContinuousStatic &line,
                                const rules::KeywordGrant &grant,
                                const QString &keyword,
                                QStringList *landwalks = nullptr)
{
    return sharedKeywordAmong(game, library, grant.sharedZones, grant.sharedRestrictions, line.player, line.source,
                              keyword, nullptr, landwalks);
}

bool anyKeywordLine(Server_Game *game, const rules::CardScriptLibrary &library)
{
    serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library);
    if (cache && cache->hasKeywordLine) {
        return *cache->hasKeywordLine;
    }
    auto finish = [cache](bool found) {
        if (cache) {
            cache->hasKeywordLine = found;
        }
        return found;
    };
    const auto isKeywordLine = [](const rules::ScriptAbility &line) {
        return rules::KeywordStaticsLinkSpec(line).hasAddKeyword() ||
               rules::KeywordStaticsLinkSpec(line).hasAddStaticAbility() ||
               rules::KeywordStaticsLinkSpec(line).hasRemoveAllAbilities() ||
               rules::KeywordStaticsLinkSpec(line).hasCantHaveKeyword();
    };
    for (const Server_Player *player : serverrules::livePlayers(game)) {
        for (const char *name :
             {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::COMMAND, ZoneNames::STACK}) {
            const Server_CardZone *zone = player->getZones().value(name);
            for (const Server_Card *source : zone ? zone->getCards() : QList<Server_Card *>()) {
                const rules::CardFace *face = (source->getFaceDown() || !serverrules::exists(source))
                                                  ? nullptr
                                                  : serverrules::textBoxFaceOf(library, source);
                if (!face) {
                    continue;
                }
                for (const rules::ScriptAbility &line : face->statics) {
                    if (isKeywordLine(line)) {
                        return finish(true);
                    }
                }
            }
        }
    }
    return finish(!serverrules::effectStaticSources(game, library).isEmpty());
}
} // namespace

bool keywordWalkActive()
{
    return keywordWalkDepth > 0;
}

bool keywordWalkRead()
{
    serverrules::noteWalkRead(serverrules::kKeywordWalkBit);
    return keywordWalkActive();
}

GrantedKeywords grantedKeywordsOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    GrantedKeywords result;
    // CR 708.2a: a face-down card has no abilities of its own but can be granted keywords, so it reads the grants; its
    // hidden face is never read (printedKeywordsOf answers nothing for it).
    if (!game || !card) {
        return result;
    }
    // A keyword line applies only in the zones its AffectedZone$ names; All reaches every zone.
    const Server_CardZone *cardZone = card->getZone();
    const QString zoneWord = cardZone ? serverrules::affectedZoneWordOf(cardZone->getName()) : QString();
    if (zoneWord.isEmpty()) {
        return result;
    }
    const bool onTable = cardZone && cardZone->getName() == ZoneNames::TABLE;
    // A card in another zone is judged on every call: the cached grant entries are battlefield lines only.
    const bool canCache = onTable && !serverrules::readingHalfway() && !keywordWalkActive() &&
                          !abilityLossWalkActive() && !serverrules::isGrantingTypes() &&
                          !CastPreviewOverlay::isOverlaid(card);
    serverrules::BoardEvalCache *cache = canCache ? serverrules::activeEvalCache(game, library) : nullptr;
    const serverrules::FactsKey key = serverrules::factsKey(card);
    const serverrules::WalkReads reads;
    if (cache) {
        if (const GrantedKeywords *kept = cache->grantedKeywords.find(key)) {
            return *kept;
        }
    }
    const serverrules::KeepableRead keepable;
    auto storeAndReturn = [cache, key, &keepable, &reads](GrantedKeywords out) {
        // Not a grant judged from greatestPower's board with a comparison left out
        if (cache && keepable.keep()) {
            cache->grantedKeywords.insert(key, out, reads.bits());
        }
        return out;
    };
    const AbilityLoss loss = game->getAutomateCardEffects() ? abilityLossOf(game, library, card) : AbilityLoss{};
    const QString unknownProtection = QString::fromLatin1(rules::kProtectionUnknownKeyword);
    const QString mayBeLostProtection = QString::fromLatin1(kProtectionMayBeLostKeyword);
    const auto addUncertain = [&result](const QStringList &kws) {
        for (const QString &kw : kws) {
            if (!result.uncertainKeywords.contains(kw)) {
                result.uncertainKeywords.append(kw);
            }
        }
    };
    // CR 613.7: remember the newest Layer 6 timestamp each keyword was granted at (0: unknown timestamp).
    const auto noteGrant = [&result](const QString &keyword, quint64 timestamp) {
        const auto it = result.keywordTimestamps.find(keyword);
        if (it == result.keywordTimestamps.end()) {
            result.keywordTimestamps.insert(keyword, timestamp);
        } else if (timestamp > it.value()) {
            it.value() = timestamp;
        }
    };
    const auto markUncertainProtection = [&] {
        if (!result.keywords.contains(unknownProtection)) {
            result.keywords.append(unknownProtection);
        }
        if (!result.keywords.contains(mayBeLostProtection)) {
            result.keywords.append(mayBeLostProtection);
        }
    };
    if (loss.kind == AbilityLossKind::Unknown) {
        result.unknown = true;
        const QStringList printed = printedKeywordsOf(library, card);
        addUncertain(printed);
        addUncertain(card->getCopyMods().addKeywords);
        if (anyProtection(printed)) {
            markUncertainProtection();
        }
    }
    if (loss.kind == AbilityLossKind::None) {
        // A copy's "except it has haste" applies in Layer 1 (CR 707.9b, 613.1a), so it carries no
        // Layer 6 timestamp: any RemoveKeyword$ static takes it (CR 613.1f), as an ability loss strips it.
        result.keywords = card->getCopyMods().addKeywords;
    }
    // CR 702.62e: a creature cast with suspend has haste while the player who cast it controls it.
    if (card->getSuspendCastBy() >= 0) {
        const Server_CardZone *zone = card->getZone();
        if (zone && zone->getName() == ZoneNames::TABLE && zone->getPlayer() &&
            zone->getPlayer()->getPlayerId() == card->getSuspendCastBy()) {
            const GrantedSurvival survival = grantedSurvives(loss, card->getTimestamp());
            if (survival == GrantedSurvival::Survives) {
                if (!result.keywords.contains(QStringLiteral("Haste"))) {
                    result.keywords.append(QStringLiteral("Haste"));
                }
                noteGrant(QStringLiteral("Haste"), card->getTimestamp());
            } else if (survival == GrantedSurvival::Unknown) {
                result.unknown = true;
                addUncertain({QStringLiteral("Haste")});
            }
        }
    }
    // A creature that entered with haste by its choice keeps it, whoever controls it.
    if (card->hasEnterHaste()) {
        const GrantedSurvival survival = grantedSurvives(loss, card->getTimestamp());
        if (survival == GrantedSurvival::Survives) {
            if (!result.keywords.contains(QStringLiteral("Haste"))) {
                result.keywords.append(QStringLiteral("Haste"));
            }
            noteGrant(QStringLiteral("Haste"), card->getTimestamp());
        } else if (survival == GrantedSurvival::Unknown) {
            result.unknown = true;
            addUncertain({QStringLiteral("Haste")});
        }
    }
    QStringList counterKeywords;
    addCounterKeywords(card, counterKeywords);
    if (!counterKeywords.isEmpty()) {
        if (loss.kind == AbilityLossKind::None) {
            for (const QString &kw : counterKeywords) {
                if (!result.keywords.contains(kw)) {
                    result.keywords.append(kw);
                }
                noteGrant(kw, 0); // counters carry no timestamp
            }
        } else {
            // Keyword counters carry no timestamp, so survival under removal is unknown.
            result.unknown = true;
            addUncertain(counterKeywords);
        }
    }
    if (loss.kind != AbilityLossKind::None && card->getZone() && card->getZone()->getPlayer()) {
        const int playerId = card->getZone()->getPlayer()->getPlayerId();
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            if (buff.targetPlayerId == playerId && buff.targetCardId == card->getId() &&
                grantedSurvives(loss, buff.timestamp, buff.removeAllAbilities) == GrantedSurvival::Unknown) {
                const QStringList buffKeywords = turnGatedKeywords(game, buff);
                if (buffKeywords.isEmpty()) {
                    continue;
                }
                result.unknown = true;
                addUncertain(buffKeywords);
                if (anyProtection(buffKeywords)) {
                    markUncertainProtection();
                }
            }
        }
    }
    if (!anyKeywordLine(game, library)) {
        return storeAndReturn(std::move(result)); // nothing on the board can grant a keyword: skip the walk
    }
    std::shared_ptr<const CachedKeywordGrants> cachedGrants;
    if (cache && onTable) {
        serverrules::ensureStaticIndex(*cache);
        if (!cache->anyStaticGrantor) {
            cachedGrants = std::static_pointer_cast<const CachedKeywordGrants>(cache->parsedKeywordGrants);
            if (!cachedGrants) {
                auto built = std::make_shared<CachedKeywordGrants>();
                auto addEntry = [&](const Server_Player *player, const Server_Card *source, const rules::CardFace *face,
                                    const rules::ScriptAbility &ability, int effectIdx, bool uncertain,
                                    quint64 timestamp) {
                    if (!rules::KeywordStaticsLinkSpec(ability).hasAddKeyword()) {
                        return;
                    }
                    std::shared_ptr<const rules::KeywordGrant> grant =
                        rules::cachedKeywordGrant(*face, ability, effectIdx < 0);
                    if (!grant->present) {
                        return;
                    }
                    CachedKeywordGrantEntry entry;
                    entry.player = player;
                    entry.source = source;
                    entry.face = face;
                    entry.ability = ability;
                    entry.effectIndex = effectIdx;
                    entry.uncertain = uncertain;
                    entry.timestamp = timestamp;
                    if (grant->supported()) {
                        entry.selectorReads = grant->affected.keywordsRead();
                        entry.gateReads = gateKeywordsRead(grant->condition);
                        entry.reader = !entry.selectorReads.isEmpty() || !entry.gateReads.isEmpty();
                        const QString affectedDef = rules::KeywordStaticsLinkSpec(ability).affectedDefined().trimmed();
                        entry.onlySelf = affectedDef == QLatin1String("Self");
                        entry.onlyAttached =
                            affectedDef == QLatin1String("Enchanted") || affectedDef == QLatin1String("Equipped");
                        entry.allLiteral = !grant->keywords.isEmpty() && !grant->hasTopCard && !grant->shared;
                        for (const QString &kw : grant->keywords) {
                            if (rules::isChosenColorProtection(kw) || rules::isChosenTypeProtection(kw) ||
                                rules::isChosenPlayerProtection(kw) || rules::isChosenTypeLandwalk(kw) ||
                                rules::isYourBasicLandwalk(kw) || rules::isVariableWard(kw, face->svars) ||
                                rules::isOwnChosenValueProtection(ability, kw, face->svars) ||
                                rules::isDefinedManaValueProtection(ability, kw)) {
                                entry.allLiteral = false;
                                break;
                            }
                        }
                        built->allNamed.append(grant->keywords);
                        built->anyReader = built->anyReader || entry.reader;
                    }
                    entry.grant = std::move(grant);
                    built->entries.append(std::move(entry));
                };
                for (const serverrules::BoardEvalCache::StaticCardRef &ref : cache->cardsWithStatics) {
                    const AbilityLoss srcLoss = abilityLossOf(game, library, ref.card);
                    const rules::CardFace *face = srcLoss.kind == AbilityLossKind::Lost
                                                      ? serverrules::faceOf(library, ref.card)
                                                      : ref.printedFace;
                    if (!face) {
                        continue;
                    }
                    const bool lossUncertain = srcLoss.kind == AbilityLossKind::Unknown;
                    for (const rules::ScriptAbility &ability : liveStaticsOf(ref.card, *face)) {
                        if (rules::effectZoneNames(ability, QStringLiteral("Battlefield"))) {
                            addEntry(ref.player, ref.card, face, ability, -1, lossUncertain, ref.card->getTimestamp());
                        }
                    }
                }
                for (const serverrules::BoardEvalCache::OffBoardStaticRef &ref : cache->offBoardStaticCards) {
                    for (const rules::ScriptAbility &ability : ref.printedFace->statics) {
                        if (rules::KeywordStaticsLinkSpec(ability).hasEffectZone() &&
                            rules::effectZoneNames(ability, ref.zoneWord)) {
                            addEntry(ref.player, ref.card, ref.printedFace, ability, -1, false, 0);
                        }
                    }
                }
                built->effectSources = serverrules::effectStaticSources(game, library);
                for (int ei = 0; ei < built->effectSources.size(); ++ei) {
                    const serverrules::EffectStaticSource &effect = built->effectSources[ei];
                    addEntry(effect.controller, effect.card, effect.face, effect.ability, ei, false, effect.timestamp);
                }
                cache->parsedKeywordGrants = built;
                cachedGrants = built;
            }
        }
    }
    const KeywordWalkGuard guard; // factsOf answers printed keywords until we leave
    ContinuousWalk walk(game, library, card);
    // `CantHaveKeyword$ Flying` ("can't have or gain flying") wins over every grant, whatever its
    // timestamp: the keywords are taken off after all grants. An undecidable selector makes the list incomplete.
    QStringList cantHave;
    QStringList mayNotHave; // what a line with an undecided selector would take off
    bool cantUnknown = false;
    walk.forEach([&](const ContinuousStatic &line) {
        if (!rules::KeywordStaticsLinkSpec(*line.ability).hasCantHaveKeyword()) {
            return;
        }
        const std::shared_ptr<const rules::KeywordRemoval> removal =
            line.face ? rules::cachedKeywordRemoval(*line.face, *line.ability)
                      : std::make_shared<const rules::KeywordRemoval>(rules::KeywordRemoval::parse(*line.ability));
        if (!removal->supported() || removal->cantHave.isEmpty()) {
            return; // a line the server can't read is manual: coverage names it
        }
        const rules::Match match = walk.affects(line, removal->affected);
        if (match == rules::Match::Unknown || (line.uncertain && match != rules::Match::No)) {
            cantUnknown = true;
            mayNotHave.append(removal->cantHave);
        } else if (match == rules::Match::Yes) {
            cantHave.append(removal->cantHave);
        }
    });
    const auto finish = [&] {
        for (const QString &keyword : cantHave) {
            result.keywords.removeAll(keyword);
            result.uncertainKeywords.removeAll(keyword);
        }
        if (cantUnknown) {
            if (mayNotHave.isEmpty()) {
                result.unknown = true;
                result.unscopedUnknown = true;
            } else {
                // Only add keywords the creature may actually have (printed/face-down, granted, EoT, or suspected)
                // that are not already stripped by a definite CantHaveKeyword$.
                const auto definitelyBarred = [&cantHave](const QString &candidate) {
                    return std::any_of(cantHave.cbegin(), cantHave.cend(), [&candidate](const QString &def) {
                        return rules::keywordRemovalMatches(def, candidate);
                    });
                };
                QStringList possible = result.keywords;
                possible.append(result.uncertainKeywords);
                bool faceUnknown = false;
                if (card->getFaceDown()) {
                    possible.append(faceDownBaseKeywords(card));
                } else if (loss.kind != AbilityLossKind::Lost) {
                    if (const rules::CardFace *swapped = serverrules::swappedTextBoxFaceOf(game, card)) {
                        possible.append(swapped->keywords);
                    } else if (const rules::CardFace *face = serverrules::printedFaceOf(library, card)) {
                        possible.append(face->keywords);
                    } else {
                        faceUnknown = true;
                    }
                }
                if (cardZone && cardZone->getPlayer()) {
                    const int ownerId = cardZone->getPlayer()->getPlayerId();
                    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
                        if (buff.targetPlayerId == ownerId && buff.targetCardId == card->getId() &&
                            (!buff.addKeywords.isEmpty() || !buff.controllerTurnKeywords.isEmpty())) {
                            possible.append(turnGatedKeywords(game, buff));
                        }
                    }
                }
                if (card->isSuspected()) {
                    possible.append(QStringLiteral("Menace"));
                }
                bool anyMatched = false;
                for (const QString &barred : std::as_const(mayNotHave)) {
                    if (faceUnknown && !definitelyBarred(barred)) {
                        addUncertain({barred});
                        anyMatched = true;
                        continue;
                    }
                    for (const QString &candidate : std::as_const(possible)) {
                        if (rules::keywordRemovalMatches(barred, candidate) && !definitelyBarred(candidate)) {
                            addUncertain({candidate});
                            anyMatched = true;
                        }
                    }
                }
                if (anyMatched) {
                    result.unknown = true;
                }
            }
        }
        return storeAndReturn(std::move(result));
    };
    if (cachedGrants && cachedGrants->entries.isEmpty()) {
        return finish();
    }
    // A grant whose selector or gate reads a keyword waits for the second pass (see below).
    struct Deferred
    {
        QStringList reads;     ///< keywords its selector tests
        QStringList adds;      ///< keywords it gave this card
        QStringList given;     ///< all keywords this grant could give
        quint64 timestamp = 0; ///< the grant line's Layer 6 timestamp
        bool mayAffect;        ///< another grant's keyword could make it reach this card
        bool mayProtect;       ///< it gives protection, and another grant's keyword could make it reach this card
    };
    QList<Deferred> deferred;
    QStringList named; ///< every keyword some keyword static grants, whoever it reaches
    bool sawReader = false;
    bool pass1Unknown = false;
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    std::optional<bool> typesMutable;
    const auto resolveGiven = [&](const ContinuousStatic &line, const QStringList &keywords, bool &givenUnknown) {
        QStringList out;
        for (const QString &keyword : keywords) {
            out.append(grantedKeywordsFor(library, players, line, keyword, givenUnknown, typesMutable));
        }
        return out;
    };
    const auto visitParsed = [&](const ContinuousStatic &line, const rules::KeywordGrant &parsedGrant,
                                 const QStringList &selectorReads, const QStringList &gateReads, bool reader,
                                 bool secondPass, bool precollected) {
        // Each written keyword is granted only while a card in SharedKeywordsZone$ matching
        // SharedRestrictions$ has it (Cairn Wanderer). A keyword that may be there stays, marked unknown.
        rules::KeywordGrant grant = parsedGrant;
        if (grant.shared) {
            QStringList kept;
            for (const QString &keyword : grant.keywords) {
                QStringList landwalks;
                const rules::Match shared = sharedKeywordMatch(game, library, line, grant, keyword, &landwalks);
                if (keyword.trimmed() == QLatin1String("Landwalk") && shared != rules::Match::No) {
                    kept.append(landwalks); // each walker's own `Landwalk:<ValidLand>`
                    if (shared == rules::Match::Unknown) {
                        result.unknown = true;
                        result.unscopedUnknown = true;
                    }
                } else if (shared == rules::Match::Yes) {
                    kept.append(keyword);
                } else if (shared == rules::Match::Unknown) {
                    kept.append(keyword);
                    result.unknown = true;
                    if (walk.affects(line, grant.affected, nullptr, false) != rules::Match::No) {
                        addUncertain({keyword}); // listed for this card, but it may not be there
                    }
                }
            }
            grant.keywords = kept;
        }
        // A keyword on a `RemoveAllAbilities$` line is granted after that line's own removal.
        const bool sameLine =
            !line.effect && line.ability && rules::KeywordStaticsLinkSpec(*line.ability).hasRemoveAllAbilities();
        const GrantedSurvival survival = grantedSurvives(loss, line.timestamp, sameLine);
        if (!grant.supported()) {
            const bool mayAffect = grant.affected.source.isEmpty() || !grant.affected.isSupported() ||
                                   walk.affects(line, grant.affected, nullptr, false) != rules::Match::No;
            if (mayAffect) {
                result.unknown = true;
                if (!secondPass && survival != GrantedSurvival::Lost) {
                    if (grant.keywords.isEmpty()) {
                        result.unscopedUnknown = true;
                    } else {
                        bool unused = false;
                        const QStringList given = resolveGiven(line, grant.keywords, unused);
                        if (given.isEmpty()) {
                            result.unscopedUnknown = true;
                        } else {
                            addUncertain(given);
                        }
                    }
                }
            }
            return;
        }
        // "as long as the top card of your library is a Goblin card, ..." is read from the live library.
        if (grant.hasTopCard) {
            const rules::Match top = serverrules::topCardOfLibraryMatches(library, line.player, grant.topCard);
            if (top == rules::Match::No) {
                return;
            }
            if (top == rules::Match::Unknown) {
                result.unknown = true;
                bool unused = false;
                const QStringList given = resolveGiven(line, grant.keywords, unused);
                if (given.isEmpty()) {
                    result.unscopedUnknown = true;
                } else {
                    addUncertain(given);
                }
                return;
            }
        }
        if (!secondPass) {
            if (!precollected) {
                named.append(grant.keywords);
                if (reader) {
                    sawReader = true;
                    return;
                }
            } else if (reader) {
                return;
            }
        } else if (!reader) {
            return;
        }
        if (survival == GrantedSurvival::Lost) {
            return;
        }
        // A line about its own permanent (or what that is attached to) gives any other card nothing, whatever
        // its condition says. The condition may count the whole board, so it isn't asked for them.
        if (!line.effect && line.ability && line.source) {
            const QString defined = rules::KeywordStaticsLinkSpec(*line.ability).affectedDefined().trimmed();
            if ((defined == QLatin1String("Self") && line.source != card) ||
                ((defined == QLatin1String("Enchanted") || defined == QLatin1String("Equipped")) &&
                 line.source->getParentCard() != card)) {
                return;
            }
        }
        const QStringList judged =
            secondPass ? keywordsSoFar(game, library, card, result.keywords, loss) : QStringList();
        // A protection or targeting keyword whose gate can't be decided may be there: not a confident No.
        const auto markUncertain = [&] {
            if (walk.affects(line, grant.affected, secondPass ? &judged : nullptr, secondPass) != rules::Match::No) {
                bool unused = false;
                const QStringList given = resolveGiven(line, grant.keywords, unused);
                if (given.isEmpty()) {
                    result.unscopedUnknown = true;
                } else {
                    addUncertain(given);
                }
                if (anyProtection(given)) {
                    markUncertainProtection();
                }
            }
        };
        if (grant.condition.conditional) {
            // A gate counting other cards' keywords sees printed ones. That is right unless something on the board
            // gives or takes that keyword.
            for (const QString &name : gateReads) {
                if (anyKeywordIs(named, name) || otherSourceOf(game, name)) {
                    result.unknown = true;
                    markUncertain();
                    return;
                }
            }
            // Read from the board on every call: a gate that fails grants nothing, one that can't be
            // decided leaves the list incomplete.
            const rules::Match gate = walk.gate(line, grant.condition);
            if (gate == rules::Match::Unknown) {
                result.unknown = true;
                markUncertain();
            }
            if (gate != rules::Match::Yes) {
                return;
            }
        }
        const rules::Match match =
            walk.affects(line, grant.affected, secondPass ? &judged : nullptr, secondPass && pass1Unknown);
        if (match == rules::Match::Unknown || (survival == GrantedSurvival::Unknown && match != rules::Match::No)) {
            bool unused = false;
            const QStringList given = resolveGiven(line, grant.keywords, unused);
            result.unknown = true;
            if (given.isEmpty()) {
                result.unscopedUnknown = true;
            } else {
                addUncertain(given);
            }
            if (anyProtection(given)) {
                if (!result.keywords.contains(unknownProtection)) {
                    result.keywords.append(unknownProtection);
                }
                if (survival == GrantedSurvival::Unknown && !result.keywords.contains(mayBeLostProtection)) {
                    result.keywords.append(mayBeLostProtection);
                }
            }
        } else if (secondPass) {
            // Judged against the list before any second-pass grant, so the order of the grants can't matter: the
            // keywords are added once every one has been judged.
            const bool mayAffect = walk.affects(line, grant.affected, &judged, true) != rules::Match::No;
            QStringList given;
            if (match == rules::Match::Yes || mayAffect) {
                bool givenUnknown = false;
                given = resolveGiven(line, grant.keywords, givenUnknown);
                if (match == rules::Match::Yes && givenUnknown) {
                    result.unknown = true;
                    if (given.isEmpty()) {
                        result.unscopedUnknown = true;
                    } else {
                        addUncertain(given);
                    }
                }
            }
            const bool mayProtect = anyProtection(given) && mayAffect;
            deferred.append({selectorReads, match == rules::Match::Yes ? given : QStringList(), given, line.timestamp,
                             mayAffect, mayProtect});
        } else if (match == rules::Match::Yes) {
            bool givenUnknown = false;
            const QStringList given = resolveGiven(line, grant.keywords, givenUnknown);
            if (givenUnknown) {
                result.unknown = true;
                if (given.isEmpty()) {
                    result.unscopedUnknown = true;
                } else {
                    addUncertain(given);
                }
            }
            for (const QString &keyword : given) {
                if (!result.keywords.contains(keyword)) {
                    result.keywords.append(keyword);
                }
                noteGrant(keyword, line.timestamp);
            }
        }
    };
    const auto visitGrant = [&](const ContinuousStatic &line, bool secondPass) {
        if (!rules::KeywordStaticsLinkSpec(*line.ability).hasAddKeyword()) {
            return;
        }
        // Off the battlefield the line is read for any zone it names (the cached parse only keeps battlefield lines).
        const std::shared_ptr<const rules::KeywordGrant> grant =
            onTable ? rules::cachedKeywordGrant(*line.face, *line.ability, line.effect == nullptr)
                    : std::make_shared<const rules::KeywordGrant>(
                          rules::KeywordGrant::parse(*line.ability, line.face->svars, line.effect == nullptr, true));
        if (!grant->present || !grant->zones.names(zoneWord)) {
            return;
        }
        const QStringList selectorReads = grant->supported() ? grant->affected.keywordsRead() : QStringList();
        const QStringList gateReads = grant->supported() ? gateKeywordsRead(grant->condition) : QStringList();
        const bool reader = !selectorReads.isEmpty() || !gateReads.isEmpty();
        visitParsed(line, *grant, selectorReads, gateReads, reader, secondPass, false);
    };
    if (cachedGrants) {
        named = cachedGrants->allNamed;
        sawReader = cachedGrants->anyReader;
        auto runCached = [&](bool secondPass) {
            for (const CachedKeywordGrantEntry &entry : cachedGrants->entries) {
                if (!entry.grant->zones.names(zoneWord)) {
                    continue; // this entry's AffectedZone$ does not name the card's zone
                }
                if (entry.onlySelf && entry.source != card) {
                    continue;
                }
                if (entry.onlyAttached && (!entry.source || entry.source->getParentCard() != card)) {
                    continue;
                }
                if (!secondPass && !entry.reader && entry.grant->supported() && entry.allLiteral && !entry.uncertain &&
                    grantedSurvives(loss, entry.timestamp) == GrantedSurvival::Survives) {
                    bool allPresent = true;
                    for (const QString &kw : entry.grant->keywords) {
                        // A newer grant of a keyword already present still moves its Layer 6 timestamp (CR 613.7).
                        if (!result.keywords.contains(kw) || entry.timestamp > result.keywordTimestamps.value(kw, 0)) {
                            allPresent = false;
                            break;
                        }
                    }
                    if (allPresent) {
                        continue;
                    }
                }
                const ContinuousStatic line{entry.player,
                                            entry.source,
                                            entry.face,
                                            &entry.ability,
                                            entry.effectIndex >= 0 ? &cachedGrants->effectSources[entry.effectIndex]
                                                                   : nullptr,
                                            entry.uncertain,
                                            entry.timestamp};
                visitParsed(line, *entry.grant, entry.selectorReads, entry.gateReads, entry.reader, secondPass, true);
            }
        };
        runCached(false);
        pass1Unknown = result.unknown;
        if (sawReader) {
            runCached(true);
        }
    } else {
        walk.forEach([&](const ContinuousStatic &line) { visitGrant(line, false); });
        pass1Unknown = result.unknown; // the second pass's keyword list may be missing a grant
        if (sawReader) {
            walk.forEach([&](const ContinuousStatic &line) { visitGrant(line, true); });
        }
    }
    if (sawReader) {
        // A second-pass grant that gives a keyword another one reads: the order would matter, so the answer is
        // unknown rather than a guess.
        bool orderedProtection = false;
        for (int i = 0; i < deferred.size(); ++i) {
            for (int j = 0; j < deferred.size(); ++j) {
                for (const QString &added : deferred[i].adds) {
                    if (i != j && deferred[j].reads.contains(added.section(QLatin1Char(':'), 0, 0).trimmed())) {
                        result.unknown = true;
                        if (deferred[j].mayAffect) {
                            if (deferred[j].given.isEmpty()) {
                                result.unscopedUnknown = true;
                            } else {
                                addUncertain(deferred[j].given);
                            }
                        }
                        // The protection depends on that order too: neither a confident No nor a confident Yes.
                        if (deferred[j].mayProtect) {
                            orderedProtection = true;
                        }
                    }
                }
            }
        }
        for (const Deferred &grant : deferred) {
            for (const QString &keyword : grant.adds) {
                if (!result.keywords.contains(keyword)) {
                    result.keywords.append(keyword);
                }
                noteGrant(keyword, grant.timestamp);
            }
        }
        if (orderedProtection) {
            markUncertainProtection();
        }
    }
    return finish();
}

void addDependentKeywords(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *card,
                          const QStringList &keywords,
                          QStringList &uncertain)
{
    if (uncertain.isEmpty() || keywordWalkActive() || !anyKeywordLine(game, library)) {
        return;
    }
    if (const serverrules::BoardEvalCache *cache = serverrules::activeEvalCache(game, library)) {
        const auto grants = std::static_pointer_cast<const CachedKeywordGrants>(cache->parsedKeywordGrants);
        if (grants && !grants->anyReader) {
            return; // no static on this board reads a keyword
        }
    }
    const AbilityLoss loss = abilityLossOf(game, library, card);
    const KeywordWalkGuard guard;
    ContinuousWalk walk(game, library, card);
    const QList<Server_Player *> players = serverrules::livePlayers(game);
    std::optional<bool> typesMutable;
    bool grew = true;
    while (grew) {
        grew = false;
        // Left out of the list and the list marked incomplete, a keyword in doubt answers neither `with` nor `without`.
        QStringList sure = keywords;
        sure.removeIf([&uncertain](const QString &keyword) { return uncertain.contains(keyword); });
        const QStringList doubted = uncertain;
        const auto inDoubt = [&doubted](const QStringList &names) {
            return std::any_of(names.cbegin(), names.cend(),
                               [&doubted](const QString &name) { return anyKeywordIs(doubted, name); });
        };
        walk.forEach([&](const ContinuousStatic &line) {
            if (!rules::KeywordStaticsLinkSpec(*line.ability).hasAddKeyword()) {
                return;
            }
            const std::shared_ptr<const rules::KeywordGrant> grant =
                rules::cachedKeywordGrant(*line.face, *line.ability, line.effect == nullptr);
            const bool sameLine = !line.effect && rules::KeywordStaticsLinkSpec(*line.ability).hasRemoveAllAbilities();
            // A line the server can't read has its keywords on the list already (grantedKeywordsOf).
            if (!grant->present || !grant->supported() ||
                !(inDoubt(grant->affected.keywordsRead()) || inDoubt(gateKeywordsRead(grant->condition))) ||
                grantedSurvives(loss, line.timestamp, sameLine) == GrantedSurvival::Lost ||
                walk.affects(line, grant->affected, &sure, true) == rules::Match::No) {
                return;
            }
            for (const QString &written : grant->keywords) {
                bool unused = false;
                for (const QString &given : grantedKeywordsFor(library, players, line, written, unused, typesMutable)) {
                    if (!uncertain.contains(given)) {
                        uncertain.append(given);
                        grew = true;
                    }
                }
            }
        });
    }
}

GrantedKeywords grantedHandKeywordsOf(Server_Game *game,
                                      const rules::CardScriptLibrary &library,
                                      const Server_Card *card,
                                      const Server_CardZone *asHand)
{
    GrantedKeywords result;
    const Server_CardZone *zone = asHand ? asHand : (card ? card->getZone() : nullptr);
    if (!game || !card || !zone || zone->getName() != ZoneNames::HAND || (!asHand && card->getFaceDown())) {
        return result;
    }
    // The walk only reads, and each line judges the same card on the same board.
    const serverrules::BoardEvalScope evalScope(game, library);
    ContinuousWalk walk(game, library, card);
    walk.forEach([&](const ContinuousStatic &line) {
        const rules::ZoneKeywordGrant grant = rules::ZoneKeywordGrant::parse(*line.ability);
        if (!grant.supported() || grant.stack || grant.graveyard) {
            return; // a line the server can't read is manual: coverage names it
        }
        // A hand card belongs to its owner, who is the one "You" names: owner == controller of the source.
        const bool mine = zone->getPlayer() == line.player;
        rules::CardFacts facts = serverrules::factsOf(library, card, mine, line.source == card,
                                                      line.source->getParentCard() == card, line.source);
        facts.ownerKnown = true;
        facts.youOwn = mine;
        rules::Match match = grant.affected.matches(facts);
        if (line.uncertain && match == rules::Match::Yes) {
            match = rules::Match::Unknown;
        }
        if (match == rules::Match::Unknown) {
            result.unknown = true;
            result.uncertainKeywords.append(grant.keywords);
        } else if (match == rules::Match::Yes) {
            for (const QString &keyword : grant.keywords) {
                if (!result.keywords.contains(keyword)) {
                    result.keywords.append(keyword);
                }
            }
        }
    });
    return result;
}

GrantedKeywords
grantedGraveyardKeywordsOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    GrantedKeywords result;
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!game || !zone || card->getFaceDown()) {
        return result;
    }
    // A spell being cast out of the graveyard is still the graveyard card for the grant that prices it.
    const bool inGrave = zone->getName() == ZoneNames::GRAVE;
    const bool castFromGrave = zone->getName() == ZoneNames::STACK &&
                               CastPreviewOverlay::castFromZoneOf(card) == QLatin1String(ZoneNames::GRAVE) &&
                               !card->isOfferedAbility() && !card->isOfferedTrigger();
    if (!inGrave && !castFromGrave) {
        return result;
    }
    const rules::CardFace *face = serverrules::printedFaceOf(library, card);
    const QString ownCost = face ? face->manaCost.trimmed() : QString();
    // `CardManaCost` in a granted keyword is the graveyard card's own mana cost (CR 118.6 without one). A bare
    // Harmonize is the same: the keyword as granted has no cost of its own.
    const auto addKeyword = [&result, &ownCost](QString keyword) {
        if (keyword == QLatin1String("Harmonize")) {
            keyword = QStringLiteral("Harmonize:CardManaCost");
        }
        if (keyword.contains(QStringLiteral("CardManaCost"))) {
            if (!rules::hasPayableManaCost(ownCost)) {
                return;
            }
            keyword.replace(QStringLiteral("CardManaCost"), ownCost);
        }
        if (!result.keywords.contains(keyword)) {
            result.keywords.append(keyword);
        }
    };
    const AbilityLoss graveLoss =
        game->getAutomateCardEffects() ? abilityLossInGraveyardOf(game, library, card) : AbilityLoss{};
    ContinuousWalk walk(game, library, card);
    walk.forEach([&](const ContinuousStatic &line) {
        const rules::ZoneKeywordGrant grant = rules::ZoneKeywordGrant::parse(*line.ability, line.face->svars);
        if (!grant.supported() || !grant.graveyard) {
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
        // A card in a graveyard belongs to its owner, who is the one "You" names: owner == controller of the source.
        const bool mine = zone->getPlayer() == line.player;
        rules::CardFacts facts = serverrules::factsOf(library, card, mine, line.source == card,
                                                      line.source->getParentCard() == card, line.source);
        facts.ownerKnown = true;
        facts.youOwn = mine;
        facts.offBattlefield = true;
        rules::Match match = grant.affected.matches(facts);
        if (line.uncertain && match == rules::Match::Yes) {
            match = rules::Match::Unknown;
        }
        // Yixlid Jailer: a grant stamped before a removal that covers the graveyard card is removed in layer 6.
        if (match != rules::Match::No) {
            switch (grantedSurvives(graveLoss, line.source->getTimestamp())) {
                case GrantedSurvival::Lost:
                    return;
                case GrantedSurvival::Unknown:
                    match = rules::Match::Unknown;
                    break;
                case GrantedSurvival::Survives:
                    break;
            }
        }
        if (match == rules::Match::Unknown) {
            result.unknown = true;
        } else if (match == rules::Match::Yes) {
            for (const QString &keyword : grant.keywords) {
                addKeyword(keyword);
            }
        }
    });
    // A resolved Pump that gave a graveyard card Escape or Unearth keeps the keyword in the play
    // book's cast keywords (FlashbackGrantHandler), which outlive the card leaving the graveyard. They read like a
    // static's grant while the card is the one they were put on (or the spell cast from it), and end with the turn.
    for (const serverrules::CastKeyword &cast : game->getPlayBook().allCastKeywords()) {
        if (cast.keyword.isEmpty() || cast.zone != QLatin1String(ZoneNames::GRAVE) ||
            cast.epoch != game->getTurnHistoryEpoch() || qobject_cast<const Server_Card *>(cast.card.data()) != card) {
            continue;
        }
        // In the graveyard it is the card as granted; on the stack, the spell is exactly one change later.
        const int expected = inGrave ? cast.zoneChanges : cast.zoneChanges + 1;
        if (cast.zoneChanges < 0 || card->getZoneChanges() != expected) {
            continue; // it left and came back: a new object (CR 400.7)
        }
        addKeyword(cast.keyword);
    }
    return result;
}

rules::AltCastSpec grantedGraveyardAltOf(Server_Game *game,
                                         const rules::CardScriptLibrary &library,
                                         const Server_Card *card,
                                         rules::AltCastSpec::Kind wanted)
{
    if (card && CastPreviewOverlay::castModeOf(card) == CastMode::Escape &&
        (wanted == rules::AltCastSpec::Harmonize || wanted == rules::AltCastSpec::JumpStart)) {
        return {}; // cast with Escape: the ability it wasn't cast with has no say in where it goes
    }
    for (const QString &keyword : grantedGraveyardKeywordsOf(game, library, card).keywords) {
        const rules::AltCastSpec spec = rules::AltCastSpec::parse(keyword);
        if (spec.kind == wanted && spec.isSupported()) {
            return spec;
        }
    }
    return {};
}

GrantedKeywords
grantedStackKeywordsOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    GrantedKeywords result;
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!game || !zone || zone->getName() != ZoneNames::STACK || card->getFaceDown() || card->isOfferedAbility() ||
        card->isOfferedTrigger()) {
        return result;
    }
    ContinuousWalk walk(game, library, card);
    walk.forEach([&](const ContinuousStatic &line) {
        const rules::ZoneKeywordGrant grant = rules::ZoneKeywordGrant::parse(*line.ability, line.face->svars);
        // An Effect-hosted stack grant carries every keyword (the cast cost, payment and trigger readers below
        // run the ones they know); a printed static keeps the shared reader's verdict.
        if (line.effect ? !rules::effectStackKeywordGrantSupported(grant) : (!grant.supported() || !grant.stack)) {
            return;
        }
        // Read from the board on every call; a gate that fails grants nothing, one that can't be decided
        // leaves the list incomplete.
        if (grant.condition.conditional) {
            const rules::Match gate = walk.gate(line, grant.condition);
            if (gate == rules::Match::Unknown) {
                result.unknown = true;
            }
            if (gate != rules::Match::Yes) {
                return;
            }
        }
        // A spell is controlled by the player whose stack it is on, who is also who cast it.
        const bool mine = zone->getPlayer() == line.player;
        rules::CardFacts facts = serverrules::factsOf(library, card, mine, line.source == card,
                                                      line.source->getParentCard() == card, line.source);
        facts.ownerKnown = true;
        facts.youOwn = mine;
        if (line.effect) {
            serverrules::markRemembered(facts, *line.effect, card); // `Card.IsRemembered`: the spell it targeted
        }
        rules::Match match = grant.affected.matches(facts);
        if (line.uncertain && match == rules::Match::Yes) {
            match = rules::Match::Unknown;
        }
        if (match == rules::Match::Unknown) {
            result.unknown = true;
        } else if (match == rules::Match::Yes) {
            for (const QString &keyword : grant.keywords) {
                if (keyword == QLatin1String("Cascade") && line.source) {
                    result.cascadeGrantors.append(line.source);
                    result.cascadeFaces.append(line.face); // each grantor is its own trigger (CR 702.85)
                }
                if (keyword == QLatin1String("Storm") && line.source) {
                    result.stormGrantors.append(line.source);
                    result.stormFaces.append(line.face); // each grant is its own Storm trigger (CR 702.40a)
                }
                if (!result.keywords.contains(keyword)) {
                    result.keywords.append(keyword);
                } else if (keyword.startsWith(QLatin1String("Affinity")) ||
                           keyword.trimmed() == QLatin1String("Undaunted")) {
                    // CR 702.41b / 702.125b: repeats are cumulative; the list names each keyword once
                    result.repeated = true;
                }
                if (line.timestamp > result.keywordTimestamps.value(keyword, 0)) {
                    result.keywordTimestamps.insert(keyword, line.timestamp);
                }
            }
        }
    });
    return result;
}

bool hasGrantedBlitz(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    QStringList keywords = grantedStackKeywordsOf(game, library, card).keywords;
    // A perpetual pump gave it to the card in hand (Riveteers Provocateur) and follows it here.
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        if (buff.duration.card.data() == card) {
            keywords += buff.addKeywords;
        }
    }
    for (const QString &keyword : std::as_const(keywords)) {
        if (!keyword.startsWith(QLatin1String("Blitz:"))) {
            continue;
        }
        const auto selector = rules::SpellAbilitySelector::parse(keyword.section(QLatin1Char(':'), 2));
        rules::SpellAbilityFacts facts;
        facts.isSpell = true;
        facts.spell = serverrules::factsOf(library, card, true);
        if (!selector.isSupported() || selector.matches(facts) != rules::Match::No) {
            return true;
        }
    }
    return false;
}

QStringList shownGrantedKeywords(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    QStringList keywords = grantedKeywordsOf(game, library, card).keywords;
    keywords.removeAll(QString::fromLatin1(kProtectionMayBeLostKeyword));
    return keywords;
}

void syncCardEffects(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage *ges)
{
    // Only a card a buff names has a summary, except while a prevention shield covers every victim.
    QSet<QPair<int, int>> buffed;
    bool shieldForAll = false;
    for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
        buffed.insert({buff.targetPlayerId, buff.targetCardId});
        shieldForAll = shieldForAll || (buff.preventAmount > 0 && buff.preventAnyVictim);
    }
    // The goaded_by / must_attack markers, computed in one pass over the board.
    const QHash<const Server_Card *, AttackRequirementMarker> markers = attackRequirementMarkers(game, library);
    Event_CardEffectsChanged event;
    const bool automate = game->getAutomateCardEffects();
    serverrules::BoardEvalScope evalScope(game, library);
    // Clients hold a card's `mana` until they are sent the card without it, so a card that stops having one (it turned
    // face down or left the table) is sent once more.
    QSet<QPair<int, int>> &manaTold = game->manaToldCards();
    QSet<QPair<int, int>> told;
    QSet<QPair<int, int>> visited;
    for (Server_Player *player : serverrules::livePlayers(game)) {
        const ManaTapper tapper(game, player, library);
        const int playerId = player->getPlayerId();
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            const QString eotBuffs = shieldForAll || buffed.contains({playerId, card->getId()})
                                         ? game->buffs().eotSummaryOf(playerId, card->getId())
                                         : QString();
            const QStringList keywords = shownGrantedKeywords(game, library, card);
            const AttackRequirementMarker marker = markers.value(card);
            const bool hidden = card->getFaceDown();
            const QStringList goadedBy = hidden ? QStringList() : marker.goadedBy;
            const QList<int> goadedByIds = hidden ? QList<int>() : marker.goadedByIds;
            const bool mustAttack = hidden ? false : marker.mustAttack;
            card->setAttackRequirementMarker(goadedBy, goadedByIds, mustAttack);
            const bool tellsMana = automate && !hidden;
            const std::optional<ManaSummary> mana = tellsMana ? tapper.summary(card) : std::nullopt;
            // Both are noted, so no short circuit.
            bool changedSinceTold = card->noteEffectsReported(eotBuffs, keywords, goadedBy, mustAttack);
            const QPair<int, int> key(playerId, card->getId());
            visited.insert(key);
            const bool wasTold = manaTold.contains(key);
            if (mana) {
                // Not told under this key yet: the card is new here (it changed control), so it is sent.
                changedSinceTold = card->noteManaReported(*mana) || !wasTold || changedSinceTold;
                told.insert(key);
            } else {
                // A card the server stops speaking for is sent again, without `mana`.
                card->forgetManaReported();
                changedSinceTold = wasTold || changedSinceTold;
            }
            if (!changedSinceTold || !ges) {
                continue;
            }
            auto *changed = event.add_cards();
            changed->set_player_id(playerId);
            changed->set_card_id(card->getId());
            if (!eotBuffs.isEmpty()) {
                changed->set_eot_buffs(eotBuffs.toStdString());
                game->buffs().eotSummaryInfoOf(playerId, card->getId(), *changed->mutable_eot_summary());
            }
            for (const QString &keyword : keywords) {
                changed->add_granted_keywords(keyword.toStdString());
            }
            for (const QString &goader : goadedBy) {
                changed->add_goaded_by(goader.toStdString());
            }
            for (const int goaderId : goadedByIds) {
                changed->add_goaded_by_player_ids(goaderId);
            }
            if (mustAttack) {
                changed->set_must_attack(true);
            }
            if (mana) {
                mana->fillProto(changed->mutable_mana());
            }
        }
    }
    if (!ges) {
        manaTold.unite(told); // nothing is sent here, so the cards clients already hold stay to be cleared
        return;
    }
    // The cards no longer on a table: an entry with nothing but the card clears what the client holds.
    for (const auto &key : std::as_const(manaTold)) {
        if (!visited.contains(key)) {
            auto *gone = event.add_cards();
            gone->set_player_id(key.first);
            gone->set_card_id(key.second);
        }
    }
    manaTold = told;
    if (event.cards_size() > 0) {
        ges->enqueueGameEvent(event, -1);
    }
}

void syncHasteStatics(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage &ges)
{
    struct HasteUpdate
    {
        Server_Player *player;
        Server_Card *card;
        bool haste;
    };
    QList<HasteUpdate> updates;
    {
        serverrules::BoardEvalScope evalScope(game, library);
        for (Server_Player *player : serverrules::livePlayers(game)) {
            for (Server_Card *card : serverrules::permanentsOf(player)) {
                bool haste = false;
                if (!card->getFaceDown()) {
                    for (const QString &keyword : combatKeywordsOf(library, card, nullptr)) {
                        if (keyword.compare(QStringLiteral("Haste"), Qt::CaseInsensitive) == 0) {
                            haste = true;
                            break;
                        }
                    }
                }
                if (haste != card->getHasteReported()) {
                    updates.append({player, card, haste});
                }
            }
        }
    }
    if (!updates.isEmpty()) {
        for (const HasteUpdate &u : updates) {
            u.player->setCardAttrHelper(ges, u.player->getPlayerId(), ZoneNames::TABLE, u.card->getId(), AttrHasHaste,
                                        u.haste ? QStringLiteral("1") : QStringLiteral("0"));
        }
        serverrules::invalidateActiveEvalCache(game);
    }
}

TargetKeywordVerdict targetKeywordVerdict(const rules::CardScriptLibrary &library,
                                          const Server_Card *card,
                                          const Server_Player *controller,
                                          const Server_Player *caster,
                                          const Server_Card *targeting,
                                          QString &reason)
{
    bool kwUnknown = false;
    const QStringList keywords = combatKeywordsOf(library, card, &kwUnknown);
    const bool opponent = controller != caster;
    bool unknown = false;
    // An Effect lets the caster target this card as though it had no shroud / hexproof.
    Server_Game *ignoreGame =
        card && card->getZone() && card->getZone()->getPlayer() ? card->getZone()->getPlayer()->getGame() : nullptr;
    const bool ignoreShroud =
        ignoreGame && serverrules::ignoresTargetProtection(ignoreGame, library, caster, card, nullptr, false);
    const bool ignoreHexproof =
        ignoreGame && serverrules::ignoresTargetProtection(ignoreGame, library, caster, card, nullptr, true);
    // A face-down permanent has no name to show (CR 708.2a).
    const QString cardName = effecthandlers::nameOf(card);
    const QString targetingName = effecthandlers::nameOf(targeting);
    for (const QString &keyword : keywords) {
        const QString name = keyword.section(QLatin1Char(':'), 0, 0).trimmed();
        if (name == QLatin1String("Shroud") && ignoreShroud) {
            continue;
        }
        if (name == QLatin1String("Hexproof") && ignoreHexproof) {
            continue;
        }
        if (name == QLatin1String("Shroud")) {
            reason = QStringLiteral("%1 has Shroud and can't be targeted").arg(cardName);
            return TargetKeywordVerdict::Blocked;
        }
        if (name == QLatin1String("Hexproof")) {
            if (!opponent) {
                continue;
            }
            const QString quality = keyword.section(QLatin1Char(':'), 1, 1).trimmed();
            if (quality.isEmpty()) {
                reason = QStringLiteral("%1 has Hexproof and can't be targeted by an opponent").arg(cardName);
                return TargetKeywordVerdict::Blocked;
            }
            const rules::ValidSelector selector = rules::keywordQualitySelector(quality);
            rules::Match match = rules::Match::Unknown;
            if (selector.isSupported() && targeting) {
                match = selector.matches(serverrules::factsOf(library, targeting, false));
            }
            if (match == rules::Match::Yes) {
                reason = QStringLiteral("%1 has %2 and can't be targeted by %3")
                             .arg(cardName,
                                  keyword.section(QLatin1Char(':'), 0, 0) + QStringLiteral(" from ") +
                                      keyword.section(QLatin1Char(':'), 2, 2),
                                  targetingName);
                return TargetKeywordVerdict::Blocked;
            }
            if (match == rules::Match::Unknown) {
                reason = QStringLiteral("%1 has %2; whether it can be targeted is not checked (resolve it by hand)")
                             .arg(cardName, keyword);
                unknown = true;
            }
        }
    }
    // Protection from a quality the targeting object has stops it targeting this permanent.
    switch (protectedFrom(library, card, targeting)) {
        case rules::Match::Yes:
            reason = QStringLiteral("%1 has protection from %2 and can't be targeted by it")
                         .arg(cardName, targeting ? targetingName : QStringLiteral("this source"));
            return TargetKeywordVerdict::Blocked;
        case rules::Match::Unknown:
            reason = QStringLiteral("%1 has protection; whether it can be targeted is not checked (resolve it by hand)")
                         .arg(cardName);
            unknown = true;
            break;
        case rules::Match::No:
            break;
    }
    if (!unknown && kwUnknown) {
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        Server_Game *game = zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr;
        QStringList uncertain;
        if (game && game->getAutomateCardEffects() && zone->getName() == ZoneNames::TABLE) {
            uncertain = grantedKeywordsOf(game, library, card).uncertainKeywords;
            const int playerId = zone->getPlayer()->getPlayerId();
            for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
                if (buff.targetPlayerId == playerId && buff.targetCardId == card->getId()) {
                    for (const QString &lost : buff.removeKeywords) {
                        uncertain.removeIf(
                            [&lost](const QString &keyword) { return rules::keywordRemovalMatches(lost, keyword); });
                    }
                }
            }
        }
        for (const QString &kw : uncertain) {
            const QString name = kw.section(QLatin1Char(':'), 0, 0).trimmed();
            if (name == QLatin1String("Shroud") && !ignoreShroud) {
                unknown = true;
                break;
            }
            if (name == QLatin1String("Hexproof") && opponent && !ignoreHexproof) {
                const QString quality = kw.section(QLatin1Char(':'), 1, 1).trimmed();
                if (quality.isEmpty()) {
                    unknown = true;
                    break;
                }
                const rules::ValidSelector selector = rules::keywordQualitySelector(quality);
                if (!selector.isSupported() || !targeting ||
                    selector.matches(serverrules::factsOf(library, targeting, false)) != rules::Match::No) {
                    unknown = true;
                    break;
                }
            }
        }
        if (unknown) {
            reason = QStringLiteral("%1 may have hexproof or shroud; whether it can be targeted is not checked "
                                    "(resolve it by hand)")
                         .arg(cardName);
        }
    }
    return unknown ? TargetKeywordVerdict::Unknown : TargetKeywordVerdict::Allowed;
}

rules::Match protectedFrom(const rules::CardScriptLibrary &library,
                           const Server_Card *protectedCard,
                           const Server_Card *source,
                           bool attached)
{
    const Server_CardZone *zone = protectedCard ? protectedCard->getZone() : nullptr;
    Server_Game *game = zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr;
    // CR 708.2a: a face-down permanent has no protection of its own, but combatKeywordsOf still returns what it is
    // granted from outside (an anthem, an Aura), and its facts are the face-down ones (colourless, nameless).
    if (!game || !game->getAutomateCardEffects()) {
        return rules::Match::No;
    }
    const QStringList keywords = combatKeywordsOf(library, protectedCard);
    const bool mayBeLost = keywords.contains(QString::fromLatin1(kProtectionMayBeLostKeyword));
    QList<rules::ProtectionSpec> specs = rules::ProtectionSpec::allIn(keywords);
    if (specs.isEmpty()) {
        return rules::Match::No;
    }
    if (!source) {
        return rules::Match::Unknown;
    }
    const Server_CardZone *sourceZone = source->getZone();
    const bool youControl = sourceZone && sourceZone->getPlayer() == zone->getPlayer();
    const rules::CardFacts facts = serverrules::factsOf(library, source, youControl, false);
    // Dynamic qualities (cardColors, colorsYouCtrl) read the holder: its own colours, and the colours of what its
    // "you" controls (the holder's controller; an attached permanent's controller when only one player controls
    // everything attached, since the keyword does not say who granted it).
    rules::ProtectionHolder holder;
    const bool needsHolder = std::any_of(specs.cbegin(), specs.cend(), [](const rules::ProtectionSpec &spec) {
        return spec.dynamic != rules::ProtectionSpec::Dynamic::None;
    });
    if (needsHolder) {
        const rules::CardFacts own = serverrules::factsOf(library, protectedCard, true, false);
        holder.colorsKnown = own.colorsKnown;
        holder.colors = own.colors;
        const auto *you = zone->getPlayer();
        bool youKnown = true;
        for (const Server_Card *attached : protectedCard->getAttachedCards()) {
            const Server_CardZone *attachedZone = attached->getZone();
            if (attachedZone && attachedZone->getPlayer() != you) {
                youKnown = false; // an Aura an opponent controls may be the grantor
            }
        }
        // `Protection from NotCommanderColorID`: the identity of the controller's commanders. With no commander the
        // identity is undefined (CR 903.4f), so the creature gets no protection from it. When another player controls
        // something attached, "your commander" may be that player's, so the answer stays unknown.
        holder.commanderColorsKnown = youKnown;
        const auto *youPlayer = qobject_cast<const Server_Player *>(you);
        holder.noCommander = youPlayer && youPlayer->getCommanders().isEmpty();
        if (!youPlayer) {
            holder.commanderColorsKnown = false;
        }
        for (const Server_Card *commander : youPlayer ? youPlayer->getCommanders() : QList<const Server_Card *>()) {
            const auto found = library.find(commander->getName());
            if (!found) {
                holder.commanderColorsKnown = false;
                break;
            }
            const QString letters = rules::colorIdentity(*found.script);
            static const QList<QPair<QChar, QString>> names = {{QLatin1Char('W'), QStringLiteral("White")},
                                                               {QLatin1Char('U'), QStringLiteral("Blue")},
                                                               {QLatin1Char('B'), QStringLiteral("Black")},
                                                               {QLatin1Char('R'), QStringLiteral("Red")},
                                                               {QLatin1Char('G'), QStringLiteral("Green")}};
            for (const auto &entry : names) {
                if (letters.contains(entry.first) && !holder.commanderColors.contains(entry.second)) {
                    holder.commanderColors.append(entry.second);
                }
            }
        }
        holder.youColorsKnown = youKnown && you->getZones().value(ZoneNames::TABLE);
        // CR 702.26b: a phased-out permanent is treated as though it doesn't exist.
        for (const Server_Card *card : serverrules::permanentsOf(youPlayer)) {
            const rules::CardFacts f = serverrules::factsOf(library, card, true, false);
            if (!f.colorsKnown) {
                holder.youColorsKnown = false;
                break;
            }
            for (const QString &color : f.colors) {
                if (!holder.youColors.contains(color)) {
                    holder.youColors.append(color);
                }
            }
        }
    }
    // "This effect doesn't remove White Ward" only spares the card that grants the protection. Two cards granting the
    // same one share a keyword, and each one's effect removes the other.
    QStringList spared;
    if (attached && std::any_of(specs.cbegin(), specs.cend(),
                                [](const rules::ProtectionSpec &spec) { return spec.hostException; })) {
        spared = selfExemptQualities(game, library, source);
        for (const Server_Card *other : protectedCard->getAttachedCards()) {
            if (spared.isEmpty()) {
                break;
            }
            if (other != source) {
                for (const QString &quality : selfExemptQualities(game, library, other)) {
                    spared.removeAll(quality);
                }
            }
        }
    }
    rules::CardFacts grantorFacts = facts;
    grantorFacts.isSource = true;
    rules::Match result = rules::Match::No;
    for (rules::ProtectionSpec &spec : specs) {
        if (!attached && spec.exceptionsAttachedOnly) {
            spec.exceptions.clear();
            spec.exceptionUnreadable = false;
        }
        const bool grantedBySource = spec.hostException && spared.contains(spec.quality);
        const rules::Match m = spec.matches(grantedBySource ? grantorFacts : facts, &holder);
        if (m == rules::Match::Yes) {
            // A lose-all-abilities effect may have removed this protection (timestamps aren't kept): not a confident
            // Yes.
            return mayBeLost ? rules::Match::Unknown : rules::Match::Yes;
        }
        if (m == rules::Match::Unknown) {
            result = rules::Match::Unknown;
        }
    }
    return result;
}
