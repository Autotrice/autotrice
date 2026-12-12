#include "server_keyword_statics.h"

#include "server_card.h"
#include "server_cardzone.h"
#include "server_effect_statics.h"
#include "server_granted_abilities.h"
#include "server_combat.h"
#include "server_game.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <optional>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/protection_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{
/// CR 122.1b: a keyword counter on a permanent gives it that keyword.
void addCounterKeywords(const Server_Card *card, QStringList &keywords)
{
    static const QHash<QString, QString> byCounter = {
        {"flying", "Flying"},         {"first strike", "First Strike"},     {"double strike", "Double Strike"},
        {"deathtouch", "Deathtouch"}, {"decayed", "Decayed"},               {"exalted", "Exalted"},
        {"haste", "Haste"},           {"hexproof", "Hexproof"},             {"indestructible", "Indestructible"},
        {"lifelink", "Lifelink"},     {"menace", "Menace"},                 {"reach", "Reach"},
        {"shadow", "Shadow"},         {"trample", "Trample"},               {"vigilance", "Vigilance"}};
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
} // namespace

GrantedKeywords grantedKeywordsOf(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card)
{
    GrantedKeywords result;
    if (!game || !card || card->getFaceDown()) {
        return result;
    }
    result.keywords = card->getCopyMods().addKeywords; // ETB-CLONE-MODS: a copy's "except it has haste"
    // KW-SUSPEND (CR 702.62e): a creature cast with suspend has haste while the player who cast it controls it.
    if (card->getSuspendCastBy() >= 0) {
        const Server_CardZone *zone = card->getZone();
        if (zone && zone->getName() == ZoneNames::TABLE && zone->getPlayer() &&
            zone->getPlayer()->getPlayerId() == card->getSuspendCastBy() &&
            !result.keywords.contains(QStringLiteral("Haste"))) {
            result.keywords.append(QStringLiteral("Haste"));
        }
    }
    addCounterKeywords(card, result.keywords);
    ContinuousWalk walk(game, library, card);
    walk.forEach([&](const ContinuousStatic &line) {
        const rules::KeywordGrant grant = rules::KeywordGrant::parse(*line.ability, line.face->svars);
        if (!grant.present) {
            return;
        }
        if (!grant.supported()) {
            result.unknown = true;
            return;
        }
        if (grant.condition.conditional) {
            // Read from the board on every call: a gate that fails grants nothing, one that can't be
            // decided leaves the list incomplete.
            const rules::Match gate = walk.gate(line, grant.condition);
            if (gate == rules::Match::Unknown) {
                result.unknown = true;
            }
            if (gate != rules::Match::Yes) {
                return;
            }
        }
        const rules::Match match = walk.affects(line, grant.affected);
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

GrantedKeywords grantedHandKeywordsOf(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        const Server_Card *card)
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
    const QStringList keywords = combatKeywordsOf(library, card);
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
                             .arg(card->getName(), keyword.section(QLatin1Char(':'), 0, 0) + QStringLiteral(" from ") +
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
    return unknown ? TargetKeywordVerdict::Unknown : TargetKeywordVerdict::Allowed;
}

rules::Match protectedFrom(const rules::CardScriptLibrary &library, const Server_Card *protectedCard, const Server_Card *source)
{
    const Server_CardZone *zone = protectedCard ? protectedCard->getZone() : nullptr;
    Server_Game *game = zone && zone->getPlayer() ? zone->getPlayer()->getGame() : nullptr;
    if (!game || !game->getAutomateCardEffects() || protectedCard->getFaceDown()) {
        return rules::Match::No;
    }
    const QList<rules::ProtectionSpec> specs = rules::ProtectionSpec::allIn(combatKeywordsOf(library, protectedCard));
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
            return rules::Match::Yes;
        }
        if (m == rules::Match::Unknown) {
            result = rules::Match::Unknown;
        }
    }
    return result;
}
