#include "server_keyword_statics.h"

#include "server_card.h"
#include "server_card_effects.h"
#include "server_cardzone.h"
#include "server_combat.h"
#include "server_effect_statics.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_lost_abilities.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/protection_spec.h>
#include <libcockatrice/rules/static_condition.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

namespace
{
/// Marker keyword (never matches a real one) saying a lose-all-abilities static may have removed a protection.
constexpr const char *kProtectionMayBeLostKeyword = "Protection:LoseAllAbilitiesMarker";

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
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (anyKeywordIs(buff.addKeywords, name) || anyKeywordIs(buff.removeKeywords, name)) {
            return true;
        }
    }
    for (const Server_Player *player : serverrules::livePlayers(game)) {
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        for (const Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
            QStringList list = card->getCopyMods().addKeywords;
            addCounterKeywords(card, list);
            if (card->isSuspected()) {
                list.append(QStringLiteral("Menace"));
            }
            if (card->getSuspendCastBy() >= 0) {
                list.append(QStringLiteral("Haste"));
            }
            if (anyKeywordIs(list, name)) {
                return true;
            }
        }
    }
    return false;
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
    if (loss.kind == AbilityLossKind::None) {
        if (const serverrules::FaceChoice chosen = serverrules::chooseFace(library, card); chosen.script) {
            list = chosen.script->faces[qMax(0, chosen.face)].keywords;
        }
    }
    const int playerId = card->getZone()->getPlayer()->getPlayerId();
    if (loss.kind == AbilityLossKind::None) {
        for (const QStringList &more : {game->eotKeywordsOf(playerId, card->getId()), granted}) {
            for (const QString &keyword : more) {
                if (!list.contains(keyword)) {
                    list.append(keyword);
                }
            }
        }
    } else {
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.addKeywords.isEmpty() || buff.targetPlayerId != playerId || buff.targetCardId != card->getId()) {
                continue;
            }
            if (grantedSurvives(loss, buff.timestamp) == GrantedSurvival::Survives) {
                for (const QString &keyword : buff.addKeywords) {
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
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.targetPlayerId == playerId && buff.targetCardId == card->getId()) {
            for (const QString &lost : buff.removeKeywords) {
                list.removeAll(lost);
            }
        }
    }
    return list;
}

/// GRANT-PARAM-KEYWORDS: the keyword @p line gives for the written @p keyword. `Protection:Card.ChosenColor` is the
/// colour the grantor chose, read now (so two grantors that chose differently give different protections); a colour not
/// chosen yet, a grant that is not the grantor's own line, or an Effect's line gives the unknown-protection keyword.
QString grantedKeywordFor(const rules::CardScriptLibrary &library, const ContinuousStatic &line, const QString &keyword)
{
    if (!rules::isChosenColorProtection(keyword)) {
        return keyword;
    }
    const QString unknown = QString::fromLatin1(rules::kProtectionUnknownKeyword);
    if (line.effect || !line.source || serverrules::printedFaceOf(library, line.source) != line.face) {
        return unknown;
    }
    static const QStringList colors = {QStringLiteral("white"), QStringLiteral("blue"), QStringLiteral("black"),
                                       QStringLiteral("red"), QStringLiteral("green")};
    const QString chosen = line.source->getChosenColor().trimmed().toLower();
    return colors.contains(chosen) ? QStringLiteral("Protection from ") + chosen : unknown;
}

QStringList printedKeywordsOf(const rules::CardScriptLibrary &library, const Server_Card *card)
{
    if (const serverrules::FaceChoice chosen = serverrules::chooseFace(library, card); chosen.script) {
        return chosen.script->faces[qMax(0, chosen.face)].keywords;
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

bool anyKeywordLine(Server_Game *game, const rules::CardScriptLibrary &library)
{
    const auto isKeywordLine = [](const rules::ScriptAbility &line) {
        return line.has(QStringLiteral("AddKeyword")) || line.has(QStringLiteral("AddStaticAbility")) ||
               line.has(QStringLiteral("RemoveAllAbilities"));
    };
    for (const Server_Player *player : serverrules::livePlayers(game)) {
        for (const char *name : {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE}) {
            const Server_CardZone *zone = player->getZones().value(name);
            for (const Server_Card *source : zone ? zone->getCards() : QList<Server_Card *>()) {
                const rules::CardFace *face = (source->getFaceDown() || !serverrules::exists(source))
                                                  ? nullptr
                                                  : serverrules::printedFaceOf(library, source);
                if (!face) {
                    continue;
                }
                for (const rules::ScriptAbility &line : face->statics) {
                    if (isKeywordLine(line)) {
                        return true;
                    }
                }
            }
        }
    }
    return !serverrules::effectStaticSources(game, library).isEmpty();
}
} // namespace

bool keywordWalkActive()
{
    return keywordWalkDepth > 0;
}

GrantedKeywords grantedKeywordsOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    GrantedKeywords result;
    if (!game || !card || card->getFaceDown()) {
        return result;
    }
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
        result.keywords = card->getCopyMods().addKeywords; // ETB-CLONE-MODS: a copy's "except it has haste"
    }
    // KW-SUSPEND (CR 702.62e): a creature cast with suspend has haste while the player who cast it controls it.
    if (card->getSuspendCastBy() >= 0) {
        const Server_CardZone *zone = card->getZone();
        if (zone && zone->getName() == ZoneNames::TABLE && zone->getPlayer() &&
            zone->getPlayer()->getPlayerId() == card->getSuspendCastBy()) {
            const GrantedSurvival survival = grantedSurvives(loss, card->getTimestamp());
            if (survival == GrantedSurvival::Survives && !result.keywords.contains(QStringLiteral("Haste"))) {
                result.keywords.append(QStringLiteral("Haste"));
            } else if (survival == GrantedSurvival::Unknown) {
                result.unknown = true;
                addUncertain({QStringLiteral("Haste")});
            }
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
            }
        } else {
            // Keyword counters carry no timestamp, so survival under removal is unknown.
            result.unknown = true;
            addUncertain(counterKeywords);
        }
    }
    if (loss.kind != AbilityLossKind::None && card->getZone() && card->getZone()->getPlayer()) {
        const int playerId = card->getZone()->getPlayer()->getPlayerId();
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (!buff.addKeywords.isEmpty() && buff.targetPlayerId == playerId &&
                buff.targetCardId == card->getId() &&
                grantedSurvives(loss, buff.timestamp) == GrantedSurvival::Unknown) {
                result.unknown = true;
                addUncertain(buff.addKeywords);
                if (anyProtection(buff.addKeywords)) {
                    markUncertainProtection();
                }
            }
        }
    }
    if (!anyKeywordLine(game, library)) {
        return result; // nothing on the board can grant a keyword: skip the walk
    }
    const KeywordWalkGuard guard; // factsOf answers printed keywords until we leave
    ContinuousWalk walk(game, library, card);
    // KEYWORD-FACTS: a grant whose selector or gate reads a keyword waits for the second pass (see below).
    struct Deferred
    {
        QStringList reads; ///< keywords its selector tests
        QStringList adds;  ///< keywords it gave this card
        QStringList given; ///< all keywords this grant could give
        bool mayAffect;    ///< another grant's keyword could make it reach this card
        bool mayProtect;   ///< it gives protection, and another grant's keyword could make it reach this card
    };
    QList<Deferred> deferred;
    QStringList named; ///< every keyword some keyword static grants, whoever it reaches
    bool sawReader = false;
    bool pass1Unknown = false;
    const auto visitGrant = [&](const ContinuousStatic &line, bool secondPass) {
        if (!line.ability->has(QStringLiteral("AddKeyword"))) {
            return;
        }
        const rules::KeywordGrant grant =
            rules::KeywordGrant::parse(*line.ability, line.face->svars, line.effect == nullptr);
        if (!grant.present) {
            return;
        }
        const GrantedSurvival survival = grantedSurvives(loss, line.timestamp);
        if (!grant.supported()) {
            result.unknown = true;
            if (!secondPass && !grant.keywords.isEmpty() && survival != GrantedSurvival::Lost) {
                QStringList given;
                for (const QString &keyword : grant.keywords) {
                    given.append(grantedKeywordFor(library, line, keyword));
                }
                const bool mayAffect = grant.affected.source.isEmpty() || !grant.affected.isSupported() ||
                                       walk.affects(line, grant.affected, nullptr, false) != rules::Match::No;
                if (mayAffect) {
                    addUncertain(given);
                }
            }
            return;
        }
        QStringList given;
        for (const QString &keyword : grant.keywords) {
            given.append(grantedKeywordFor(library, line, keyword));
        }
        const QStringList selectorReads = grant.affected.keywordsRead();
        const QStringList gateReads = gateKeywordsRead(grant.condition);
        const bool reader = !selectorReads.isEmpty() || !gateReads.isEmpty();
        if (!secondPass) {
            named.append(given);
            if (reader) {
                sawReader = true;
                return;
            }
        } else if (!reader) {
            return;
        }
        if (survival == GrantedSurvival::Lost) {
            return;
        }
        const QStringList judged =
            secondPass ? keywordsSoFar(game, library, card, result.keywords, loss) : QStringList();
        // A protection or targeting keyword whose gate can't be decided may be there: not a confident No.
        const auto markUncertain = [&] {
            if (walk.affects(line, grant.affected, secondPass ? &judged : nullptr, secondPass) != rules::Match::No) {
                addUncertain(given);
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
            result.unknown = true;
            addUncertain(given);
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
            const bool mayProtect = anyProtection(given) && mayAffect;
            deferred.append(
                {selectorReads, match == rules::Match::Yes ? given : QStringList(), given, mayAffect, mayProtect});
        } else if (match == rules::Match::Yes) {
            for (const QString &keyword : given) {
                if (!result.keywords.contains(keyword)) {
                    result.keywords.append(keyword);
                }
            }
        }
    };
    walk.forEach([&](const ContinuousStatic &line) { visitGrant(line, false); });
    pass1Unknown = result.unknown; // the second pass's keyword list may be missing a grant
    if (sawReader) {
        walk.forEach([&](const ContinuousStatic &line) { visitGrant(line, true); });
        // A second-pass grant that gives a keyword another one reads: the order would matter, so the answer is
        // unknown rather than a guess.
        bool orderedProtection = false;
        for (int i = 0; i < deferred.size(); ++i) {
            for (int j = 0; j < deferred.size(); ++j) {
                for (const QString &added : deferred[i].adds) {
                    if (i != j && deferred[j].reads.contains(added.section(QLatin1Char(':'), 0, 0).trimmed())) {
                        result.unknown = true;
                        if (deferred[j].mayAffect) {
                            addUncertain(deferred[j].given);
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
            }
        }
        if (orderedProtection) {
            markUncertainProtection();
        }
    }
    return result;
}

GrantedKeywords
grantedHandKeywordsOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    GrantedKeywords result;
    const Server_CardZone *zone = card ? card->getZone() : nullptr;
    if (!game || !zone || zone->getName() != ZoneNames::HAND || card->getFaceDown()) {
        return result;
    }
    ContinuousWalk walk(game, library, card);
    walk.forEach([&](const ContinuousStatic &line) {
        const rules::ZoneKeywordGrant grant = rules::ZoneKeywordGrant::parse(*line.ability);
        if (!grant.supported()) {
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

void syncHasteStatics(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage &ges)
{
    for (Server_Player *player : serverrules::livePlayers(game)) {
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        if (!table) {
            continue;
        }
        for (Server_Card *card : table->getCards()) {
            bool haste = false;
            if (!card->getFaceDown() && serverrules::exists(card)) {
                for (const QString &keyword : combatKeywordsOf(library, card, nullptr)) {
                    if (keyword.compare(QStringLiteral("Haste"), Qt::CaseInsensitive) == 0) {
                        haste = true;
                        break;
                    }
                }
            }
            if (haste != card->getHasteReported()) {
                player->setCardAttrHelper(ges, player->getPlayerId(), ZoneNames::TABLE, card->getId(), AttrHasHaste,
                                          haste ? QStringLiteral("1") : QStringLiteral("0"));
            }
        }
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
    for (const QString &keyword : keywords) {
        const QString name = keyword.section(QLatin1Char(':'), 0, 0).trimmed();
        if (name == QLatin1String("Shroud")) {
            reason = QStringLiteral("%1 has Shroud and can't be targeted").arg(card->getName());
            return TargetKeywordVerdict::Blocked;
        }
        if (name == QLatin1String("Hexproof")) {
            if (!opponent) {
                continue;
            }
            const QString quality = keyword.section(QLatin1Char(':'), 1, 1).trimmed();
            if (quality.isEmpty()) {
                reason = QStringLiteral("%1 has Hexproof and can't be targeted by an opponent").arg(card->getName());
                return TargetKeywordVerdict::Blocked;
            }
            const rules::ValidSelector selector = rules::ValidSelector::parse(quality);
            rules::Match match = rules::Match::Unknown;
            if (selector.isSupported() && targeting) {
                match = selector.matches(serverrules::factsOf(library, targeting, false));
            }
            if (match == rules::Match::Yes) {
                reason = QStringLiteral("%1 has %2 and can't be targeted by %3")
                             .arg(card->getName(),
                                  keyword.section(QLatin1Char(':'), 0, 0) + QStringLiteral(" from ") +
                                      keyword.section(QLatin1Char(':'), 2, 2),
                                  targeting->getName());
                return TargetKeywordVerdict::Blocked;
            }
            if (match == rules::Match::Unknown) {
                reason = QStringLiteral("%1 has %2; whether it can be targeted is not checked (resolve it by hand)")
                             .arg(card->getName(), keyword);
                unknown = true;
            }
        }
    }
    // KW-PROTECTION: protection from a quality the targeting object has stops it targeting this permanent.
    switch (protectedFrom(library, card, targeting)) {
        case rules::Match::Yes:
            reason = QStringLiteral("%1 has protection from %2 and can't be targeted by it")
                         .arg(card->getName(), targeting ? targeting->getName() : QStringLiteral("this source"));
            return TargetKeywordVerdict::Blocked;
        case rules::Match::Unknown:
            reason = QStringLiteral("%1 has protection; whether it can be targeted is not checked (resolve it by hand)")
                         .arg(card->getName());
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
            for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
                if (buff.targetPlayerId == playerId && buff.targetCardId == card->getId()) {
                    for (const QString &lost : buff.removeKeywords) {
                        uncertain.removeAll(lost);
                    }
                }
            }
        }
        for (const QString &kw : uncertain) {
            const QString name = kw.section(QLatin1Char(':'), 0, 0).trimmed();
            if (name == QLatin1String("Shroud")) {
                unknown = true;
                break;
            }
            if (name == QLatin1String("Hexproof") && opponent) {
                const QString quality = kw.section(QLatin1Char(':'), 1, 1).trimmed();
                if (quality.isEmpty()) {
                    unknown = true;
                    break;
                }
                const rules::ValidSelector selector = rules::ValidSelector::parse(quality);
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
                         .arg(card->getName());
        }
    }
    return unknown ? TargetKeywordVerdict::Unknown : TargetKeywordVerdict::Allowed;
}

rules::Match
protectedFrom(const rules::CardScriptLibrary &library, const Server_Card *protectedCard, const Server_Card *source)
{
    const Server_CardZone *zone = protectedCard ? protectedCard->getZone() : nullptr;
    Server_Game *game = zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr;
    if (!game || !game->getAutomateCardEffects() || protectedCard->getFaceDown()) {
        return rules::Match::No;
    }
    const QStringList keywords = combatKeywordsOf(library, protectedCard);
    const bool mayBeLost = keywords.contains(QString::fromLatin1(kProtectionMayBeLostKeyword));
    const QList<rules::ProtectionSpec> specs = rules::ProtectionSpec::allIn(keywords);
    if (specs.isEmpty()) {
        return rules::Match::No;
    }
    if (!source) {
        return rules::Match::Unknown;
    }
    const Server_CardZone *sourceZone = source->getZone();
    const bool youControl = sourceZone && sourceZone->getPlayer() == zone->getPlayer();
    const rules::CardFacts facts = serverrules::factsOf(library, source, youControl, false);
    rules::Match result = rules::Match::No;
    for (const rules::ProtectionSpec &spec : specs) {
        const rules::Match m = spec.matches(facts);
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
