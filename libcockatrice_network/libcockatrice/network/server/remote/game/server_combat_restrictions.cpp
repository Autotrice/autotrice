#include "server_combat_restrictions.h"

#include "effect_handler.h"
#include "effect_support.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_counter.h"
#include "server_effect_statics.h"
#include "server_eval_cache.h"
#include "server_game.h"
#include "server_granted_abilities.h"
#include "server_keyword_statics.h"
#include "server_player.h"
#include "server_rules_support.h"
#include "server_text_box_swap.h"

#include <QSet>
#include <algorithm>
#include <functional>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/rules/attack_restrict.h>
#include <libcockatrice/rules/block_restrict.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/combat_restriction.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/goad_static.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>
#include <vector>

using effecthandlers::nameOf;
using serverrules::tableCard;

/// IGNORE-LANDWALK: whether a face-up permanent's `Mode$ IgnoreLandWalk` lets creatures with @p keyword
/// (`Landwalk:X` or `Xwalk`) be blocked as though they didn't have it. `ValidKeyword$ Landwalk:X` names one landwalk,
/// `Landwalk` every landwalk, and no ValidKeyword at all every landwalk too (Staff of the Ages). A `ValidBlocker$`
/// line (Street Savvy) only helps the blocking creature it names: it applies when @p blocker is given and matches,
/// and not at all for the attacker-only advisory checks.
bool landwalkIgnored(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     const QString &keyword,
                     const Server_Card *blocker)
{
    QString type = rules::landwalkSelectorText(keyword);
    if (type.isEmpty() || !game || !game->getAutomateCardEffects()) {
        return false;
    }
    const serverrules::BoardEvalScope evalScope(game, library);
    for (Server_Player *player : serverrules::livePlayers(game)) {
        for (const Server_Card *source : serverrules::permanentsOf(player)) {
            const rules::CardFace *face = source->getFaceDown() ? nullptr : serverrules::faceOf(library, source);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &ability : face->statics) {
                if (ability.api != QLatin1String("IgnoreLandWalk")) {
                    continue;
                }
                if (!rules::effectZoneNames(ability, QStringLiteral("Battlefield"))) {
                    continue;
                }
                const QString validKeyword = ability.param(QStringLiteral("ValidKeyword")).trimmed();
                if (!validKeyword.isEmpty() && validKeyword != QLatin1String("Landwalk") &&
                    validKeyword != QStringLiteral("Landwalk:") + type) {
                    continue;
                }
                const QString validBlocker = ability.param(QStringLiteral("ValidBlocker")).trimmed();
                if (validBlocker.isEmpty()) {
                    return true;
                }
                if (!blocker) {
                    continue; // no block to judge: a blocker-scoped line changes no attacker-only verdict
                }
                const Server_Player *sourceController =
                    source->getZone() ? qobject_cast<Server_Player *>(source->getZone()->getPlayer()) : nullptr;
                const Server_Player *blockerController =
                    blocker->getZone() ? qobject_cast<Server_Player *>(blocker->getZone()->getPlayer()) : nullptr;
                const rules::CardFacts facts =
                    serverrules::factsOf(library, blocker, sourceController && sourceController == blockerController,
                                         blocker == source, source->getParentCard() == blocker, source, false);
                if (rules::ValidSelector::parse(validBlocker).matches(facts) == rules::Match::Yes) {
                    return true;
                }
            }
        }
    }
    return false;
}

namespace
{
/// Whether a Declares* static's Affected$ player selector covers @p target, as seen from @p controller.
bool declaresAppliesTo(const QString &affected, const Server_Player *controller, const Server_Player *target)
{
    for (const QString &raw : affected.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QString part = raw.trimmed();
        if (part == QLatin1String("Player")) {
            return true;
        }
        if (part == QLatin1String("You") || part == QLatin1String("Player.You")) {
            if (target == controller) {
                return true;
            }
        } else if (part == QLatin1String("Opponent") || part == QLatin1String("Player.Opponent") ||
                   part == QLatin1String("Player.Other")) {
            if (target != controller) {
                return true;
            }
        }
    }
    return false;
}

/// The declarer a Declares* line gives for @p owner: the static's controller, or the attacking player. -1 when the
/// line's gate can't be judged now (it then changes nothing).
int declarerOf(Server_Game *game,
               const rules::CardScriptLibrary &library,
               const rules::DeclaresCombat &declares,
               bool attackers,
               Server_Player *controller,
               const Server_Card *source,
               const rules::CardFace *face)
{
    if (declares.condition.conditional) {
        if (!face || !declares.condition.unmeasurable(face->svars).isEmpty()) {
            return -1;
        }
        const QList<Server_Player *> players = serverrules::livePlayers(game);
        const bool typesMutable = serverrules::anyTypeChangingStatic(players, library);
        const rules::BoardView board = serverrules::buildBoard(players, library, controller, source, typesMutable);
        if (declares.condition.evaluate(declares.condition.measure(board, face->svars)) != rules::Match::Yes) {
            return -1;
        }
    }
    const rules::DeclaresCombat::Declarer declarer = attackers ? declares.attackerDeclarer : declares.blockerDeclarer;
    return declarer == rules::DeclaresCombat::AttackingPlayer ? game->getActivePlayer() : controller->getPlayerId();
}

} // namespace

int declarationController(Server_Game *game, const rules::CardScriptLibrary &library, int ownerId, bool attackers)
{
    int result = ownerId;
    if (!game->getAutomateCardEffects()) {
        return result;
    }
    const serverrules::BoardEvalScope evalScope(game, library);
    auto *owner = qobject_cast<Server_Player *>(game->getPlayers().value(ownerId, nullptr));
    if (!owner) {
        return result;
    }
    auto consider = [&](Server_Player *controller, const Server_Card *source, const rules::CardFace *face,
                        const rules::ScriptAbility &ability) {
        const rules::DeclaresCombat declares = rules::DeclaresCombat::parse(ability);
        if (!declares.isSupported() || (attackers ? !declares.attackers : !declares.blockers) ||
            !declaresAppliesTo(declares.affected, controller, owner)) {
            return;
        }
        if (const int declarer = declarerOf(game, library, declares, attackers, controller, source, face);
            declarer >= 0) {
            result = declarer;
        }
    };
    for (Server_Player *controller : serverrules::livePlayers(game)) {
        for (const Server_Card *source : serverrules::permanentsOf(controller)) {
            const rules::CardFace *face = source->getFaceDown() ? nullptr : serverrules::faceOf(library, source);
            if (!face) {
                continue;
            }
            for (const rules::ScriptAbility &ability : face->statics) {
                consider(controller, source, face, ability);
            }
        }
    }
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, library)) {
        consider(effect.controller, effect.card, nullptr, effect.ability);
    }
    return result;
}

namespace
{

/// Whether a live permanent or Effect carries a `Mode$ @p api` static; those ("can block creatures with shadow as
/// though ...") are not read, so a keyword verdict that one could change stays unknown.
bool anyStaticOf(Server_Game *game, const rules::CardScriptLibrary &library, const QString &api)
{
    for (Server_Player *player : serverrules::livePlayers(game)) {
        for (const Server_Card *source : serverrules::permanentsOf(player)) {
            const rules::CardFace *face = source->getFaceDown() ? nullptr : serverrules::faceOf(library, source);
            for (const rules::ScriptAbility &ability : face ? face->statics : QList<rules::ScriptAbility>()) {
                if (ability.api == api) {
                    return true;
                }
            }
        }
    }
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, library)) {
        if (effect.ability.api == api) {
            return true;
        }
    }
    return false;
}

QString describeCost(const rules::Cost &cost)
{
    QStringList parts;
    for (const rules::ManaShard &shard : cost.mana.shards) {
        parts.append(QLatin1Char('{') + shard.text + QLatin1Char('}'));
    }
    if (cost.tap) {
        parts.append(QStringLiteral("{T}"));
    }
    for (const rules::CostPart &part : cost.parts) {
        parts.append(part.raw);
    }
    return parts.join(QLatin1Char(' '));
}

/// CanBlockIfReach: a static lets @p blocker block @p attacker as though it had reach.
bool blocksAsThoughReach(Server_Game *game,
                         const rules::CardScriptLibrary &library,
                         const Server_Card *attacker,
                         const Server_Card *blocker)
{
    const auto playerOf = [](const Server_Card *card) {
        const Server_CardZone *zone = card ? card->getZone() : nullptr;
        return zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
    };
    return combatBlocksAsThoughReach(game, library, attacker, playerOf(attacker), blocker, playerOf(blocker));
}

/// COMBAT-REQS: why @p blocker may not block @p attacker as far as evasion goes (empty when it may): flying (needs
/// flying or reach), shadow (both or neither), protection from the blocker, and landwalk when the blocker's controller
/// has the land type. Shadow and landwalk are only judged when the keywords of both are fully known and no
/// `CanBlockIfShadow` static is around. Menace is judged by the caller (it needs a second blocker). Fear, intimidate,
/// skulk (power) and horsemanship are judged the same way, each only when the colours / types / power it needs are
/// known.
QString evasionReason(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      const Server_Card *attacker,
                      const Server_Card *blocker)
{
    bool attackerUnknown = false;
    const QStringList attackerKeywords = combatKeywordsOf(library, attacker, &attackerUnknown);
    bool blockerUnknown = false;
    const QStringList keywords = combatKeywordsOf(library, blocker, &blockerUnknown);
    const bool unknown = attackerUnknown || blockerUnknown;
    if (attackerKeywords.contains(QStringLiteral("Flying")) && !keywords.contains(QStringLiteral("Flying")) &&
        !keywords.contains(QStringLiteral("Reach")) && !blocksAsThoughReach(game, library, attacker, blocker)) {
        return QStringLiteral("%1 has flying; %2 needs flying or reach to block it")
            .arg(nameOf(attacker), nameOf(blocker));
    }
    if (protectedFrom(library, attacker, blocker) == rules::Match::Yes) {
        return QStringLiteral("%1 has protection from %2 and can't be blocked by it")
            .arg(nameOf(attacker), nameOf(blocker));
    }
    if (unknown) {
        return {};
    }
    if (attackerKeywords.contains(QStringLiteral("Shadow")) != keywords.contains(QStringLiteral("Shadow")) &&
        !anyStaticOf(game, library, QStringLiteral("CanBlockIfShadow"))) {
        return attackerKeywords.contains(QStringLiteral("Shadow"))
                   ? QStringLiteral("%1 has shadow; only a creature with shadow can block it").arg(nameOf(attacker))
                   : QStringLiteral("%1 has shadow and can block only creatures with shadow").arg(nameOf(blocker));
    }
    // Horsemanship (CR 702.31): only a creature with horsemanship can block it.
    if (attackerKeywords.contains(QStringLiteral("Horsemanship")) &&
        !keywords.contains(QStringLiteral("Horsemanship"))) {
        return QStringLiteral("%1 has horsemanship; only a creature with horsemanship can block it")
            .arg(nameOf(attacker));
    }
    const bool fear = attackerKeywords.contains(QStringLiteral("Fear"));
    const bool intimidate = attackerKeywords.contains(QStringLiteral("Intimidate"));
    const bool skulk = attackerKeywords.contains(QStringLiteral("Skulk"));
    if (fear || intimidate || skulk) {
        // Judged only when the blocker's colours, types and power are fully known.
        const rules::CardFacts attackerFacts = serverrules::factsOf(library, attacker, true, false);
        const rules::CardFacts blockerFacts = serverrules::factsOf(library, blocker, false, false);
        const bool blockerTypesKnown = blockerFacts.typesKnown && !blockerFacts.typesMutable;
        const bool artifact = blockerTypesKnown && blockerFacts.types.contains(QStringLiteral("Artifact"));
        if (skulk && blockerFacts.powerKnown && attackerFacts.powerKnown && blockerFacts.power > attackerFacts.power) {
            return QStringLiteral("%1 has skulk; %2 has greater power and can't block it")
                .arg(nameOf(attacker), nameOf(blocker));
        }
        if (fear && blockerTypesKnown && blockerFacts.colorsKnown && !artifact &&
            !blockerFacts.colors.contains(QStringLiteral("Black"))) {
            return QStringLiteral("%1 has fear; only artifact and/or black creatures can block it")
                .arg(nameOf(attacker));
        }
        if (intimidate && blockerTypesKnown && blockerFacts.colorsKnown && attackerFacts.colorsKnown && !artifact) {
            bool shares = false;
            for (const QString &color : attackerFacts.colors) {
                shares = shares || blockerFacts.colors.contains(color);
            }
            if (!shares) {
                return QStringLiteral("%1 has intimidate; only artifact creatures and/or creatures that share a "
                                      "color with it can block it")
                    .arg(nameOf(attacker));
            }
        }
    }
    const Server_Player *defender =
        blocker->getZone() ? qobject_cast<const Server_Player *>(blocker->getZone()->getPlayer()) : nullptr;
    // ILLEGAL-BLOCKS refuses only a certainly illegal block. A type-changing static the server doesn't model (Blood
    // Moon) can take land types away from the attacker's lands (Landwalk:YourBasic) and from the defender's, so the
    // printed types prove no landwalk then; grantedKeywordsFor() leaves Landwalk:YourBasic raw for the same reason.
    if (defender && !serverrules::anyTypeChangingStatic(serverrules::livePlayers(defender->getGame()), library)) {
        for (const QString &keyword : attackerKeywords) {
            // LANDWALK-FORMS: `Landwalk:<ValidLand>` (basic type, snow, nonbasic, legendary, several types) or `Xwalk`;
            // `Landwalk:ChosenType` and `Landwalk:YourBasic` are resolved from the board first.
            QStringList types;
            if (const QString typeText = rules::landwalkSelectorText(keyword); !typeText.isEmpty()) {
                types.append(typeText);
            } else if (rules::isChosenTypeLandwalk(keyword)) {
                const QString chosen = attacker->getChosenType().trimmed();
                if (!chosen.isEmpty()) {
                    types.append(chosen);
                }
            } else if (rules::isYourBasicLandwalk(keyword)) {
                static const QStringList basics = {QStringLiteral("Plains"), QStringLiteral("Island"),
                                                   QStringLiteral("Swamp"), QStringLiteral("Mountain"),
                                                   QStringLiteral("Forest")};
                const Server_CardZone *zone = attacker->getZone();
                const auto *controller = zone ? qobject_cast<const Server_Player *>(zone->getPlayer()) : nullptr;
                for (const Server_Card *land :
                     controller ? serverrules::permanentsOf(controller) : QList<Server_Card *>()) {
                    const rules::CardFacts facts = serverrules::factsOf(library, land, true, false);
                    if (land->getFaceDown() || !facts.typesKnown || !facts.types.contains(QStringLiteral("Land"))) {
                        continue;
                    }
                    for (const QString &basic : basics) {
                        if (facts.types.contains(basic) && !types.contains(basic)) {
                            types.append(basic);
                        }
                    }
                }
            }
            for (const QString &typeText : types) {
                const rules::ValidSelector selector = rules::ValidSelector::parse(typeText);
                if (!selector.isSupported() ||
                    landwalkIgnored(defender->getGame(), library, QStringLiteral("Landwalk:") + typeText, blocker)) {
                    continue;
                }
                for (const Server_Card *land : serverrules::permanentsOf(defender)) {
                    const rules::CardFacts facts = serverrules::factsOf(library, land, true, false);
                    if (!land->getFaceDown() && facts.typesKnown && facts.types.contains(QStringLiteral("Land")) &&
                        selector.matches(facts) == rules::Match::Yes) {
                        return QStringLiteral("%1 has landwalk (%2) and the defending player controls a %3; it can't "
                                              "be blocked")
                            .arg(nameOf(attacker), keyword.section(QLatin1Char(':'), 0, 1), typeText);
                    }
                }
            }
        }
    }
    return {};
}

/// Whether @p blocker could be made to block @p attacker: nothing certainly bars the block (a static, evasion, detain,
/// suspect or a Pump's can't-block) and no static asks a cost for it. A restriction beats a requirement, and nobody has
/// to pay a cost to obey one (rule 509.1c).
bool canBeMadeToBlock(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      const CombatAttack &attack,
                      const Server_Card *attacker,
                      const Server_Card *blocker);

bool menaceHasPartner(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      const CombatAttack &attack,
                      const Server_Card *attacker,
                      const Server_Card *blocker,
                      int defenderPlayerId,
                      const QSet<QPair<int, int>> &blocking)
{
    if (!combatKeywordsOf(library, attacker).contains(QStringLiteral("Menace")) || !attack.blockers.isEmpty()) {
        return true;
    }
    auto *defenderPlayer = qobject_cast<Server_Player *>(game->getPlayers().value(defenderPlayerId, nullptr));
    if (!defenderPlayer) {
        return false;
    }
    for (const Server_Card *other : serverrules::permanentsOf(defenderPlayer)) {
        if (other == blocker ||
            (other->getTapped() && !combatBlocksAsThoughUntapped(game, library, other, defenderPlayerId)) ||
            other->getFaceDown() || blocking.contains({defenderPlayerId, other->getId()})) {
            continue;
        }
        const rules::CardFacts facts = serverrules::factsOf(library, other, true, false);
        if (!facts.typesKnown || !facts.types.contains(QStringLiteral("Creature"))) {
            continue;
        }
        if (canBeMadeToBlock(game, library, attack, attacker, other)) {
            return true;
        }
    }
    return false;
}

/// PUMP-MUST-BE-BLOCKED: whether @p blocker is able to block @p attacker: untapped, face up, a creature that isn't
/// barred by a Pump's can't-block or suspected, isn't certainly barred (blockVerdict), and has a menace partner when
/// one is needed.
bool ableToBlock(Server_Game *game,
                 const rules::CardScriptLibrary &library,
                 const CombatAttack &attack,
                 const Server_Card *attacker,
                 const Server_Card *blocker,
                 int defenderPlayerId,
                 const QSet<QPair<int, int>> &blocking)
{
    if ((blocker->getTapped() && !combatBlocksAsThoughUntapped(game, library, blocker, defenderPlayerId)) ||
        blocker->getFaceDown() || blocker->isSuspected()) {
        return false;
    }
    const rules::CardFacts facts = serverrules::factsOf(library, blocker, true, false);
    if (!facts.typesKnown || !facts.types.contains(QStringLiteral("Creature")) ||
        combatKeywordsOf(library, blocker).contains(QString::fromLatin1(rules::kPumpCantBlock))) {
        return false;
    }
    return canBeMadeToBlock(game, library, attack, attacker, blocker) &&
           menaceHasPartner(game, library, attack, attacker, blocker, defenderPlayerId, blocking);
}

struct Context
{
    Server_Game *game;
    const rules::CardScriptLibrary &library;
    QList<CombatIssue> issues;
    int total = 0;
    /// CANT-BLOCK-BY: the value of X / Y for the restriction being judged (its source's power, `Count$CardPower`).
    std::optional<int> xValue;
    /// ILLEGAL-BLOCKS: judging one block (blockVerdict) instead of listing issues. certainNo is set when a restriction
    /// that the server could fully read bars the block of judgeCard (of judgePlayer); unsure when one it couldn't read
    /// might.
    bool judge = false;
    int judgePlayer = -1;
    int judgeCard = -1;
    bool certainNo = false;
    bool unsure = false;
    /// The judged block is allowed only if a cost is paid (CantBlockUnless).
    bool needsPayment = false;
    /// Attackers (player id, card id) that a readable CantAttack or attack cost bars in this pass: a creature is never
    /// required to attack when it can't, nor when it would have to pay a cost to (CR 508.1d).
    QSet<QPair<int, int>> attackBarred;
    /// ATTACK-REQ (#4306): read only the attack requirements (MustAttack / PlayerMustAttack / goad / buffs).
    bool requirementsOnly = false;
    /// ATTACK-REQ: the current declaration is already confirmed, so creatures that became able later are not new
    /// requirements for this combat.
    bool attackersConfirmed = false;
    /// ATTACK-REQ: the requirements already unmet when the attackers were confirmed; these stay reported.
    QSet<QPair<int, int>> unmetAtConfirm;
    QString noReason;

    void banBlock(int playerId, int cardId, const QString &reason)
    {
        add(playerId, cardId, reason);
        if (judge && !certainNo && playerId == judgePlayer && cardId == judgeCard) {
            certainNo = true;
            noReason = reason;
        }
    }

    void add(int playerId, int cardId, const QString &reason)
    {
        ++total;
        if (issues.size() < COMBAT_RESTRICTION_ISSUE_CAP) {
            issues.append({playerId, cardId, reason});
        }
    }
};

/// GOAD-STATIC: the (creature id, goading player id) pairs for @p activePlayer's creatures: goad buffs, then each
/// live `Goad$ True` static whose gate and affected set are Yes (the goader is the static's controller now). A line
/// that can't be read for certain goads nothing.
QList<QPair<int, int>> goadedCreatures(Context &ctx, int activePlayer)
{
    QList<QPair<int, int>> result;
    auto add = [&result](int cardId, int goaderId) {
        if (!result.contains({cardId, goaderId})) {
            result.append({cardId, goaderId});
        }
    };
    for (const EndOfTurnBuff &buff : ctx.game->getEotBuffs()) {
        if (buff.goadedBy >= 0 && buff.targetPlayerId == activePlayer) {
            add(buff.targetCardId, buff.goadedBy);
        }
    }
    const auto players = ctx.game->getPlayers();
    auto *player = qobject_cast<Server_Player *>(players.value(activePlayer, nullptr));
    const Server_CardZone *table = player ? player->getZones().value(ZoneNames::TABLE) : nullptr;
    if (!table) {
        return result;
    }
    for (const Server_Card *candidate : table->getCards()) {
        if (candidate->getFaceDown() || !serverrules::exists(candidate)) {
            continue;
        }
        ContinuousWalk walk(ctx.game, ctx.library, candidate);
        walk.forEach(
            [&](const ContinuousStatic &line) {
                if (!line.ability->has(QStringLiteral("Goad")) || !line.player) {
                    return;
                }
                const rules::GoadStatic goad = rules::GoadStatic::parse(*line.ability, line.face->svars);
                if (!goad.supported() ||
                    (goad.condition.conditional && walk.gate(line, goad.condition) != rules::Match::Yes) ||
                    walk.affects(line, goad.affected) != rules::Match::Yes) {
                    return;
                }
                add(candidate->getId(), line.player->getPlayerId());
            },
            QStringLiteral("Goad"));
    }
    return result;
}

/// The name of player @p playerId, or "player N" when they are no longer seated.
QString playerName(Server_Game *game, int playerId)
{
    const auto *player = qobject_cast<const Server_Player *>(game->getPlayers().value(playerId, nullptr));
    return player ? player->getPlayerName() : QStringLiteral("player %1").arg(playerId);
}

/// Whether @p selector says yes for @p card as seen from the source's controller; unknown counts as no.
bool matches(Context &ctx,
             const rules::ValidSelector &selector,
             const Server_Card *card,
             const Server_Card *source,
             int cardPlayerId,
             int sourcePlayerId,
             const serverrules::EffectStaticSource *effect = nullptr)
{
    rules::CardFacts facts = serverrules::factsOf(ctx.library, card, cardPlayerId == sourcePlayerId, card == source,
                                                  source->getParentCard() == card, source);
    if (effect) {
        serverrules::markRemembered(facts, *effect, card);
    }
    facts.xValue = ctx.xValue;
    return selector.matches(facts) == rules::Match::Yes;
}

int zoneSize(const Server_Player *player, const QString &zoneName)
{
    const Server_CardZone *zone = player->getZones().value(zoneName);
    return zone ? int(zone->getCards().size()) : 0;
}

/// Whether @p card passes the properties @p restriction keeps beside its selector.
bool passesCardTests(Context &ctx,
                     const QList<rules::CombatRestriction::CardTest> &tests,
                     const Server_Card *card,
                     int controllerId,
                     const Server_Card *source = nullptr)
{
    using T = rules::CombatRestriction::CardTest;
    const Server_CardZone *cardZone = card->getZone();
    Server_Player *cardPlayer = cardZone ? qobject_cast<Server_Player *>(cardZone->getPlayer()) : nullptr;
    for (const T &test : tests) {
        bool holds = false;
        switch (test.test) {
            case T::Named:
                holds = effectsupport::currentNameOf(ctx.library, card) == test.value; // empty when face down
                break;
            case T::Keyword:
                holds = combatKeywordsOf(ctx.library, card).contains(test.value);
                break;
            case T::EnchantedByYourAura:
                for (const Server_Card *aura : card->getAttachedCards()) {
                    const Server_CardZone *zone = aura->getZone();
                    if (!aura->getFaceDown() && zone && zone->getPlayer() &&
                        zone->getPlayer()->getPlayerId() == controllerId &&
                        rules::ValidSelector::parse(QStringLiteral("Aura"))
                                .matches(serverrules::factsOf(ctx.library, aura, true, false)) == rules::Match::Yes) {
                        holds = true;
                        break;
                    }
                }
                break;
            case T::ToughnessAbovePower: {
                const rules::CardFacts facts = serverrules::factsOf(ctx.library, card, true, false);
                holds = facts.powerKnown && facts.power < facts.toughness;
                break;
            }
            case T::ManaValueEven: {
                const rules::CardFacts facts = serverrules::factsOf(ctx.library, card, true, false);
                holds = facts.cmcKnown && facts.cmc % 2 == 0;
                break;
            }
            case T::IsGoaded:
                if (cardPlayer) {
                    for (const auto &goaded : goadedCreatures(ctx, cardPlayer->getPlayerId())) {
                        if (goaded.first == card->getId()) {
                            holds = true;
                            break;
                        }
                    }
                }
                break;
            case T::ControllerCastSpell: {
                // An unrecorded cast (a truncated history) is never taken as "none": the creature may still go.
                const auto history = ctx.game->getTurnHistory();
                if (!cardPlayer || !history ||
                    (test.value == QLatin1String("Opponent") && cardPlayer->getPlayerId() == controllerId) ||
                    (test.value == QLatin1String("You") && cardPlayer->getPlayerId() != controllerId)) {
                    return false;
                }
                for (const rules::TurnCast &cast : history->casts) {
                    if (cast.casterId == cardPlayer->getPlayerId()) {
                        holds = true;
                        break;
                    }
                }
                if (!holds && history->castsTruncated) {
                    return false;
                }
                break;
            }
            case T::NoName:
                holds = card->getFaceDown() || card->getName().isEmpty();
                break;
            case T::ControllerIsMonarch:
                holds = cardPlayer &&
                        ctx.game->getDesignationHolder(Command_SetDesignation::MONARCH) == cardPlayer->getPlayerId();
                break;
            case T::ControlledByEnchantedOwner: {
                const Server_Card *host = source ? source->getParentCard() : nullptr;
                const Server_CardZone *hostZone = host ? host->getZone() : nullptr;
                auto *hostPlayer = hostZone ? qobject_cast<Server_Player *>(hostZone->getPlayer()) : nullptr;
                Server_Player *owner = nullptr;
                if (hostPlayer) {
                    // Only the owner matters here, not whether the card could return to them.
                    effectsupport::findOwner(ctx.game, host, hostPlayer, owner);
                }
                if (!owner) {
                    return false; // unknown owner: never report, whichever way the test is negated
                }
                holds = owner == cardPlayer;
                break;
            }
        }
        if (holds == test.negate) {
            return false;
        }
    }
    return true;
}

/// CantBlockBy `ValidAttackerRelative$`: whether @p attacker's stat compares that way with @p blocker's own value.
bool relativeHolds(Context &ctx,
                   const rules::CombatRestriction &restriction,
                   const rules::CardFace &sourceFace,
                   const Server_Card *attacker,
                   const Server_Card *blocker)
{
    if (restriction.relativeVar.isEmpty()) {
        return true;
    }
    const rules::CardFacts a = serverrules::factsOf(ctx.library, attacker, true, false);
    const rules::CardFacts b = serverrules::factsOf(ctx.library, blocker, true, false);
    if (!a.powerKnown || !b.powerKnown) {
        return false;
    }
    const bool toughness =
        sourceFace.svars.value(restriction.relativeVar).trimmed() == QLatin1String("Count$CardToughness");
    const int lhs = restriction.relativeStat == QLatin1String("power") ? a.power : a.toughness;
    const int rhs = toughness ? b.toughness : b.power;
    const QString &op = restriction.relativeOp;
    return op == QLatin1String("GE")   ? lhs >= rhs
           : op == QLatin1String("LE") ? lhs <= rhs
           : op == QLatin1String("EQ") ? lhs == rhs
           : op == QLatin1String("GT") ? lhs > rhs
                                       : lhs < rhs;
}

/// Whether @p restriction's monarch and hand/exile gates let it apply for @p controller.
bool extraGatesHold(Context &ctx, const rules::CombatRestriction &restriction, const Server_Player *controller)
{
    if (restriction.whileMonarch &&
        ctx.game->getDesignationHolder(Command_SetDesignation::MONARCH) != controller->getPlayerId()) {
        return false;
    }
    const auto &gate = restriction.zoneGate;
    if (gate.zone.isEmpty()) {
        return true;
    }
    const QString zoneName = gate.zone == QLatin1String("Hand") ? ZoneNames::HAND : ZoneNames::EXILE;
    int count = 0;
    if (gate.ownOnly) {
        count = zoneSize(controller, zoneName);
    } else {
        for (const Server_Player *player : serverrules::livePlayers(ctx.game)) {
            count += zoneSize(player, zoneName);
        }
    }
    return gate.holds(count);
}

/// Whether @p attack's defender matches @p restriction's Target$ filter: `You` (as seen from @p controllerId) or
/// any of its permanent/planeswalker/battle selectors, judged against the attacked card as seen from @p source's
/// controller (so `OppCtrl` reads correctly when the defender isn't @p controllerId's own permanent).
bool defenderMatches(Context &ctx,
                     const rules::CombatRestriction &restriction,
                     const CombatAttack &attack,
                     int controllerId,
                     const Server_Card *source,
                     const serverrules::EffectStaticSource *effect = nullptr)
{
    using R = rules::CombatRestriction;
    if (restriction.targetAttackedBySourceThisTurn) {
        const auto sourceKey = qMakePair(quintptr(source), source->getZoneChanges());
        return ctx.game->getTurnHistory()->attackedPlayersBySource.value(sourceKey).contains(attack.defenderPlayerId);
    }
    if (restriction.defenderMask == R::AnyDefender && restriction.defenderSelectors.isEmpty()) {
        return true;
    }
    if (attack.defenderCardId < 0) {
        if (attack.defenderPlayerId == controllerId && (restriction.defenderMask & R::ControllerPlayer) != 0) {
            return true;
        }
        if ((restriction.defenderMask & R::CardOwner) != 0 && source) {
            const int ownerId = source->getOwnerPlayerId() >= 0 ? source->getOwnerPlayerId() : controllerId;
            if (attack.defenderPlayerId == ownerId) {
                return true;
            }
        }
        if (!effect) {
            return false;
        }
        // A player the Effect stored: `Target$ Player.IsRemembered` / `MustAttack$ ChosenPlayer`.
        if ((restriction.defenderMask & R::RememberedPlayer) != 0 &&
            effect->rememberedPlayers.contains(attack.defenderPlayerId)) {
            return true;
        }
        return (restriction.defenderMask & R::ChosenPlayer) != 0 && effect->chosenPlayerId &&
               *effect->chosenPlayerId == attack.defenderPlayerId;
    }
    const Server_Card *defenderCard = tableCard(ctx.game, attack.defenderPlayerId, attack.defenderCardId);
    if ((restriction.defenderMask & R::CardOwnerWalkers) != 0 && source && defenderCard &&
        !defenderCard->getFaceDown() &&
        serverrules::factsOf(ctx.library, defenderCard, true, true).types.contains(QStringLiteral("Planeswalker"))) {
        const int ownerId = source->getOwnerPlayerId() >= 0 ? source->getOwnerPlayerId() : controllerId;
        if (attack.defenderPlayerId == ownerId) {
            return true;
        }
    }
    if (restriction.defenderSelectors.isEmpty()) {
        return false;
    }
    if (!defenderCard || defenderCard->getFaceDown()) {
        return false;
    }
    for (const rules::ValidSelector &selector : restriction.defenderSelectors) {
        if (matches(ctx, selector, defenderCard, source, attack.defenderPlayerId, controllerId, effect)) {
            return true;
        }
    }
    return false;
}

/// The player a `MustAttack$ EffectSource` / `EnchantedController` requirement points at: who has the source (or the
/// permanent it is attached to) on the battlefield. -1 when there is none.
int requiredDefender(Context &ctx, const rules::CombatRestriction &restriction, const Server_Card *source)
{
    const Server_Card *wanted =
        restriction.defenderMask == rules::CombatRestriction::EnchantedController ? source->getParentCard() : source;
    for (const Server_Player *player : serverrules::livePlayers(ctx.game)) {
        const Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        if (wanted && table && table->getCards().contains(const_cast<Server_Card *>(wanted))) {
            return player->getPlayerId();
        }
    }
    return -1;
}

/// Whether @p attack ignores whom a MustAttack static wants attacked although another declaration would obey it.
bool missesRequiredDefender(Context &ctx,
                            const rules::CombatRestriction &restriction,
                            const CombatAttack &attack,
                            int controllerId,
                            const Server_Card *source,
                            const serverrules::EffectStaticSource *effect)
{
    using R = rules::CombatRestriction;
    const int attackerId = attack.attackerPlayerId;
    if (restriction.defenderMask == R::ControllerPlayer) {
        return controllerId != attackerId && (attack.defenderPlayerId != controllerId || attack.defenderCardId >= 0);
    }
    if (restriction.defenderMask == R::OtherPlayer) {
        const QList<Server_Player *> players = serverrules::livePlayers(ctx.game);
        return attack.defenderPlayerId == controllerId &&
               std::any_of(players.begin(), players.end(), [&](const Server_Player *other) {
                   return other->getPlayerId() != attackerId && other->getPlayerId() != controllerId;
               });
    }
    if (restriction.defenderMask == R::RememberedPlayer) {
        return !effect || !effect->rememberedPlayers.contains(attack.defenderPlayerId);
    }
    if (restriction.defenderMask == R::ChosenPlayer) {
        return !effect || !effect->chosenPlayerId || *effect->chosenPlayerId != attack.defenderPlayerId;
    }
    if (restriction.defenderMask == R::SourcePermanent || restriction.defenderMask == R::EnchantedController) {
        const int wanted = requiredDefender(ctx, restriction, source);
        const int wantedCard = restriction.defenderMask == R::SourcePermanent ? source->getId() : -1;
        return wanted >= 0 && wanted != attackerId &&
               (attack.defenderPlayerId != wanted || attack.defenderCardId != wantedCard);
    }
    return false;
}

QString mustAttackReason(const rules::CombatRestriction &restriction)
{
    using R = rules::CombatRestriction;
    switch (restriction.defenderMask) {
        case R::OtherPlayer:
            return QStringLiteral("%1 must attack a player other than %2's controller if able");
        case R::SourcePermanent:
            return QStringLiteral("%1 must attack %2 if able");
        case R::EnchantedController:
            return QStringLiteral("%1 must attack the controller of what %2 enchants if able");
        case R::RememberedPlayer:
            return QStringLiteral("%1 must attack the remembered player if able");
        case R::ChosenPlayer:
            return QStringLiteral("%1 must attack the chosen player if able");
        default:
            return QStringLiteral("%1 must attack %2's controller if able");
    }
}

int countOn(Context &ctx, const Server_Player *player, const QString &type)
{
    int count = 0;
    for (const Server_Card *card : serverrules::permanentsOf(player)) {
        const rules::CardFacts facts = serverrules::factsOf(ctx.library, card, true, false);
        if (!card->getFaceDown() && facts.typesKnown && facts.types.contains(type)) {
            ++count;
        }
    }
    return count;
}

/// Whether one `UnlessDefender$` test holds for @p defender (the player attacked, or the controller of the
/// planeswalker attacked); a type the server cannot read counts as not matching.
bool defenderTestHolds(Context &ctx,
                       const rules::CombatRestriction::DefenderTest &test,
                       const Server_Player *defender,
                       const Server_Player *controller,
                       const Server_Card *source)
{
    using T = rules::CombatRestriction::DefenderTest;
    bool holds = false;
    switch (test.test) {
        case T::Controls: {
            for (const Server_Card *card : serverrules::permanentsOf(defender)) {
                if (!card->getFaceDown() &&
                    matches(ctx, test.selector, card, source, defender->getPlayerId(), controller->getPlayerId())) {
                    holds = true;
                    break;
                }
            }
            break;
        }
        case T::Monarch:
            holds = ctx.game->getDesignationHolder(Command_SetDesignation::MONARCH) == defender->getPlayerId();
            break;
        case T::Poisoned: {
            const Server_Counter *poison = defender->getCounters().value(defender->getPoisonCounterId(), nullptr);
            holds = poison && poison->getCount() > 0;
            break;
        }
        case T::FewerCreatures:
            holds = countOn(ctx, defender, QStringLiteral("Creature")) <
                    countOn(ctx, controller, QStringLiteral("Creature"));
            break;
        case T::GraveyardAtLeast:
            holds = zoneSize(defender, ZoneNames::GRAVE) >= test.count;
            break;
        case T::FewerLands:
            holds = countOn(ctx, defender, QStringLiteral("Land")) < countOn(ctx, controller, QStringLiteral("Land"));
            break;
    }
    return holds != test.negate;
}

/// Whether `UnlessDefender$` lets the attacker through for @p attack: any of the tests holds for the defending player.
bool unlessDefenderAllows(Context &ctx,
                          const rules::CombatRestriction &restriction,
                          const CombatAttack &attack,
                          const Server_Player *controller,
                          const Server_Card *source)
{
    if (restriction.unlessDefender.isEmpty()) {
        return false;
    }
    const auto participants = ctx.game->getPlayers();
    const auto *defender = qobject_cast<const Server_Player *>(participants.value(attack.defenderPlayerId, nullptr));
    if (!defender) {
        return true; // no one to judge against: stay out of the way
    }
    for (const auto &test : restriction.unlessDefender) {
        if (defenderTestHolds(ctx, test, defender, controller, source)) {
            return true;
        }
    }
    return false;
}

/// The direction @p source's `DefenderNotNearestToYouInChosenDirection` static applies (empty when another
/// permanent's choice takes its place, so only one such static bars an attack). Each source's static is its own
/// continuous effect for as long as it is on the battlefield (CR 611.3a); a face marked `NonStackingEffect` (Mystic
/// Barrier: "the last chosen direction") yields to the permanent still on the battlefield whose direction was chosen
/// most recently, by the order the choices were made (a permanent that chose again at its upkeep made the latest
/// choice, whenever it entered). Read live, so the next most recent choice applies once that permanent leaves, and
/// undoing a choice restores the direction and its place in the order together. A face without the mark (Pramikon)
/// keeps its own direction.
QString effectiveChosenDirection(Context &ctx, const Server_Card *source)
{
    if (!source) {
        return QString();
    }
    const rules::CardFace *face = source->getFaceDown() ? nullptr : serverrules::faceOf(ctx.library, source);
    if (!face || !rules::isNonStackingEffect(*face)) {
        return source->getChosenParity();
    }
    const Server_Card *winner = source;
    for (const Server_Player *player : serverrules::livePlayers(ctx.game)) {
        for (const Server_Card *card : serverrules::permanentsOf(player)) {
            if (card == source || card->getChosenParity().isEmpty() || card->getFaceDown()) {
                continue;
            }
            const rules::CardFace *other = serverrules::faceOf(ctx.library, card);
            if (other && rules::hasChosenDirectionStatic(*other) && rules::isNonStackingEffect(*other) &&
                (winner->getChosenParity().isEmpty() ||
                 card->getChosenParitySequence() > winner->getChosenParitySequence())) {
                winner = card;
            }
        }
    }
    return winner == source ? source->getChosenParity() : QString();
}

/// `DefenderNotNearestToYouInChosenDirection$`: whether @p attack goes at a player other than the nearest opponent of
/// the attacking player in the direction @p source chose (stored as "Left" / "Right"). Players are taken in seat
/// order and one who has left the game is skipped; left is the next seat, as the turn order passes to the left. A
/// source with no direction chosen bars nothing. Only a player or a planeswalker is judged: the restriction names no
/// battle, so an attack on a battle is never barred, whoever controls or protects it.
bool defenderNotNearestChosen(Context &ctx, const CombatAttack &attack, const Server_Card *source)
{
    const QString chosen = effectiveChosenDirection(ctx, source);
    if (chosen != QLatin1String("Left") && chosen != QLatin1String("Right")) {
        return false;
    }
    if (attack.defenderCardId >= 0) {
        const Server_Card *target = tableCard(ctx.game, attack.defenderPlayerId, attack.defenderCardId);
        if (!target ||
            !serverrules::factsOf(ctx.library, target, true, true).types.contains(QStringLiteral("Planeswalker"))) {
            return false;
        }
    }
    const int step = chosen == QLatin1String("Right") ? Server_Game::SEAT_STEP_RIGHT : Server_Game::SEAT_STEP_LEFT;
    const int nearest = ctx.game->nextSeatFrom(attack.attackerPlayerId, step);
    return nearest >= 0 && nearest != attack.defenderPlayerId;
}

} // namespace

static QList<CombatIssue> restrictionPass(Context &ctx, const QList<CombatAttack> &attacks, bool blockersDeclared);

/// Whether @p card, controlled by @p playerId, is detained (CR 701.35): it can't attack or block.
static bool isDetained(Server_Game *game, int playerId, const Server_Card *card)
{
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.detainedBy >= 0 && buff.targetPlayerId == playerId && buff.targetCardId == card->getId()) {
            return true;
        }
    }
    return false;
}

/// CR 508.1d: whether @p attacker has no legal, free attack left: against every defender (each opponent, and their
/// planeswalkers and battles) except @p skipDefender, a readable CantAttack bars it or it could attack only by paying a
/// cost (a controller is never required to pay one). Each defender is judged by the same pass that judges a declared
/// attack. False when there is no such defender, and when a restriction can't be read: it bars nothing here.
/// @p noBattles leaves battles out of the defenders (a "you or planeswalkers you control" requirement).
static bool attackBarredEverywhere(Server_Game *game,
                                   const rules::CardScriptLibrary &library,
                                   const Server_Card *attacker,
                                   int skipDefender = -1,
                                   int onlyDefender = -1,
                                   bool noBattles = false,
                                   bool *unknown = nullptr,
                                   const QList<CombatAttack> *otherAttacks = nullptr)
{
    const int activePlayer = game->getActivePlayer();
    bool any = false;
    bool anyUnknown = false;
    for (Server_Player *defender : serverrules::livePlayers(game)) {
        if (defender->getPlayerId() == activePlayer || defender->getPlayerId() == skipDefender ||
            (onlyDefender >= 0 && defender->getPlayerId() != onlyDefender)) {
            continue;
        }
        QList<int> targets{-1};
        for (const Server_Card *permanent : serverrules::permanentsOf(defender)) {
            const rules::CardFacts facts = serverrules::factsOf(library, permanent, true, true);
            if (facts.typesKnown && (facts.types.contains(QStringLiteral("Planeswalker")) ||
                                     (!noBattles && facts.types.contains(QStringLiteral("Battle"))))) {
                targets.append(permanent->getId());
            }
        }
        for (const int defenderCardId : targets) {
            CombatAttack probe;
            probe.attackerPlayerId = activePlayer;
            probe.attackerCardId = attacker->getId();
            probe.defenderPlayerId = defender->getPlayerId();
            probe.defenderCardId = defenderCardId;
            QList<CombatAttack> probed;
            if (otherAttacks) {
                for (const CombatAttack &other : *otherAttacks) {
                    if (!(other.attackerPlayerId == activePlayer && other.attackerCardId == attacker->getId())) {
                        probed.append(other);
                    }
                }
            }
            probed.append(probe);
            Context probeCtx{game, library, {}, 0};
            probeCtx.judge = true; // statics only: no must-attack or goad advice, so no recursion
            restrictionPass(probeCtx, probed, false);
            anyUnknown = anyUnknown || probeCtx.unsure;
            if (!probeCtx.attackBarred.contains({activePlayer, attacker->getId()})) {
                if (unknown) {
                    *unknown = anyUnknown;
                }
                return false;
            }
            any = true;
        }
    }
    if (unknown) {
        *unknown = anyUnknown;
    }
    return any;
}

/// ATTACK-REQ (#4306): whether @p card, controlled by @p playerId (the active player), is able to attack (CR 508.1d).
/// Unknown when its types or keywords could not be read or an attack restriction could not be judged. @p onlyDefender
/// limits it to attacking that player (and their permanents); @p noBattles leaves battles out of the targets.
static rules::Match ableToAttack(Server_Game *game,
                                 const rules::CardScriptLibrary &library,
                                 const Server_Card *card,
                                 int playerId,
                                 const QList<CombatAttack> &attacks = {},
                                 int onlyDefender = -1,
                                 bool noBattles = false)
{
    if (!card || card->getFaceDown() || !serverrules::exists(card)) {
        return rules::Match::No;
    }
    // A creature that is already attacking was able to attack; tapping it or its summoning sickness no longer says
    // it could not attack another opponent (CR 508.1d, checked while it attacks its goader).
    const bool alreadyAttacking = std::any_of(attacks.cbegin(), attacks.cend(), [&](const CombatAttack &attack) {
        return attack.attackerPlayerId == playerId && attack.attackerCardId == card->getId();
    });
    if (!alreadyAttacking && card->getTapped()) {
        return rules::Match::No;
    }
    if (playerId != game->getActivePlayer()) {
        return rules::Match::No; // only the active player's creatures can attack
    }
    const rules::CardFacts facts = serverrules::factsOf(library, card, true, true);
    if (facts.typesKnown && !facts.types.contains(QStringLiteral("Creature"))) {
        return rules::Match::No;
    }
    bool unknown = !facts.typesKnown || facts.typesMutable;
    bool keywordUnknown = false;
    const QStringList keywords = combatKeywordsOf(library, card, &keywordUnknown);
    if (keywords.contains(QString::fromLatin1(rules::kPumpCantAttack)) || isDetained(game, playerId, card)) {
        return rules::Match::No;
    }
    bool anyDefender = false;
    bool someDefender = false;
    for (const Server_Player *defender : serverrules::livePlayers(game)) {
        if (defender->getPlayerId() == playerId || (onlyDefender >= 0 && defender->getPlayerId() != onlyDefender)) {
            continue;
        }
        anyDefender = true;
        const int defenderId = defender->getPlayerId();
        if (keywords.contains(QStringLiteral("Defender")) &&
            !combatIgnoresDefender(game, library, card, playerId, defenderId)) {
            continue;
        }
        if (!alreadyAttacking && card->getSummoningSick() && !keywords.contains(QStringLiteral("Haste")) &&
            !combatAttacksAsThoughHaste(game, library, card, playerId, defenderId, -1)) {
            continue;
        }
        someDefender = true;
        break;
    }
    if (!anyDefender || !someDefender) {
        return rules::Match::No;
    }
    bool barredUnknown = false;
    if (attackBarredEverywhere(game, library, card, -1, onlyDefender, noBattles, &barredUnknown, &attacks)) {
        return rules::Match::No;
    }
    return (unknown || keywordUnknown || barredUnknown) ? rules::Match::Unknown : rules::Match::Yes;
}

/// CR 508.1d (Encore): whether @p token could attack player @p playerId (the player, not a planeswalker or battle) in
/// this declaration without paying a cost: a creature, not detained, not barred by "can't attack", Defender (unless
/// ignored), summoning sickness, or a static (CantAttack, OnlyAttackAlone against the other declared attackers, an
/// AttackCost, which a controller is never required to pay). The static checks run the same pass that judges a
/// declared attack, with the token's attack on the player in place of its own.
static rules::Match ableToAttackPlayer(Server_Game *game,
                                       const rules::CardScriptLibrary &library,
                                       const Server_Card *token,
                                       int playerId,
                                       const QList<CombatAttack> &attacks)
{
    const int activePlayer = game->getActivePlayer();
    const rules::CardFacts facts = serverrules::factsOf(library, token, true, true);
    if (facts.typesKnown && !facts.types.contains(QStringLiteral("Creature"))) {
        return rules::Match::No;
    }
    if (isDetained(game, activePlayer, token)) {
        return rules::Match::No;
    }
    const bool alreadyAttacking = std::any_of(attacks.cbegin(), attacks.cend(), [&](const CombatAttack &attack) {
        return attack.attackerPlayerId == activePlayer && attack.attackerCardId == token->getId();
    });
    bool keywordUnknown = false;
    const QStringList keywords = combatKeywordsOf(library, token, &keywordUnknown);
    if (keywords.contains(QString::fromLatin1(rules::kPumpCantAttack)) ||
        (keywords.contains(QStringLiteral("Defender")) &&
         !combatIgnoresDefender(game, library, token, activePlayer, playerId)) ||
        (!alreadyAttacking && token->getSummoningSick() && !keywords.contains(QStringLiteral("Haste")) &&
         !combatAttacksAsThoughHaste(game, library, token, activePlayer, playerId))) {
        return rules::Match::No;
    }
    CombatAttack probe;
    probe.attackerPlayerId = activePlayer;
    probe.attackerCardId = token->getId();
    probe.defenderPlayerId = playerId;
    probe.defenderCardId = -1;
    QList<CombatAttack> probed;
    for (const CombatAttack &attack : attacks) {
        if (!(attack.attackerPlayerId == activePlayer && attack.attackerCardId == token->getId())) {
            probed.append(attack);
        }
    }
    probed.append(probe);
    Context probeCtx{game, library, {}, 0};
    probeCtx.judge = true; // statics only: no must-attack or goad advice, so no recursion
    restrictionPass(probeCtx, probed, false);
    if (probeCtx.attackBarred.contains({activePlayer, token->getId()})) {
        return rules::Match::No;
    }
    const bool unknown = !facts.typesKnown || facts.typesMutable || keywordUnknown || probeCtx.unsure;
    return unknown ? rules::Match::Unknown : rules::Match::Yes;
}

/// One source of combat static lines: a face-up permanent, a static granted to it, or an Effect lasting until end of
/// turn. `face` holds the SVars the lines name (a granted line's grantor, not the receiver).
struct Holder
{
    Server_Player *controller;
    const Server_Card *source;
    QList<rules::ScriptAbility> statics;
    bool fromEffect;
    const serverrules::EffectStaticSource *effect = nullptr; ///< FX-S4: what `IsRemembered` reads
    /// AG2: the face whose SVars the lines name. A granted line holds its grantor's, not the receiver's.
    const rules::CardFace *face = nullptr;
};

/// Every combat-static holder on the board, in the order the restriction pass reads them.
QList<Holder> combatHolders(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const QList<Server_Player *> &livePlayers,
                            QList<serverrules::EffectStaticSource> &effectSources)
{
    QList<Holder> holders;
    // AG2: combat statics granted to a permanent (Continuous `AddStaticAbility$`, an Animate's `staticAbilities$`).
    const StaticGrants grantedStatics(game, library, false, true);
    for (Server_Player *controller : livePlayers) {
        for (const Server_Card *source : serverrules::permanentsOf(controller)) {
            const rules::CardFace *face = source->getFaceDown() ? nullptr : serverrules::faceOf(library, source);
            if (face) {
                holders.append({controller, source, face->statics, false, nullptr, face});
            }
            if (!grantedStatics.empty()) {
                // One holder per grantor face: the lines' SVars come from it, "Self" is the receiver.
                QList<Holder> byFace;
                for (const GrantedStatic &granted : grantedStatics.of(source)) {
                    if (granted.uncertain) {
                        continue;
                    }
                    auto it = std::find_if(byFace.begin(), byFace.end(),
                                           [&](const Holder &h) { return h.face == granted.face; });
                    if (it == byFace.end()) {
                        byFace.append({controller, source, {}, false, nullptr, granted.face});
                        it = byFace.end() - 1;
                    }
                    it->statics.append(granted.ability);
                }
                holders += byFace;
            }
        }
    }
    effectSources = serverrules::effectStaticSources(game, library);
    for (const serverrules::EffectStaticSource &effect : effectSources) {
        holders.append({effect.controller, effect.card, {effect.ability}, true, &effect, nullptr});
    }
    return holders;
}

/// ATTACK-REQ (#4306): whether any live static could be a Goad / MustAttack / PlayerMustAttack / AttackRequirement
/// line. A cheap pre-scan so the large-board phase and turn commands don't build the full combat holder list when
/// nothing can require an attack. Granted statics (AddStaticAbility, Animate buffs) and effects are checked
/// conservatively.
static bool mayHaveAttackRequirementStatics(Server_Game *game,
                                            const rules::CardScriptLibrary &library,
                                            const QList<Server_Player *> &livePlayers)
{
    if (!game->getEffectStatics().isEmpty() || !game->textBoxSwaps().isEmpty()) {
        return true;
    }
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (!buff.addStatics.isEmpty()) {
            return true;
        }
    }
    for (const Server_Player *player : livePlayers) {
        // The battlefield plus the zones a static can work from (`EffectZone$`, read by ContinuousWalk).
        for (const char *zoneName :
             {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::COMMAND, ZoneNames::STACK}) {
            const Server_CardZone *zone = player->getZones().value(zoneName);
            if (!zone) {
                continue;
            }
            for (const Server_Card *card : zone->getCards()) {
                if (card->getFaceDown()) {
                    continue;
                }
                // Printed face only: an ability-loss strip can only remove a requirement static (a false positive
                // here is harmless), and it is the expensive walk on a large board.
                const rules::CardFace *face = serverrules::printedFaceOf(library, card);
                if (!face) {
                    continue;
                }
                for (const rules::ScriptAbility &line : face->statics) {
                    if (line.has(QStringLiteral("Goad")) || line.has(QStringLiteral("MustAttack")) ||
                        line.has(QStringLiteral("AddStaticAbility")) || line.api.contains(QLatin1String("Goad")) ||
                        line.api.contains(QLatin1String("MustAttack")) ||
                        line.api.contains(QLatin1String("AttackRequirement"))) {
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

static bool mayHaveAttackRequirements(Server_Game *game,
                                      const rules::CardScriptLibrary &library,
                                      const QList<Server_Player *> &livePlayers)
{
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.goadedBy >= 0 || buff.mustAttackPlayerId >= 0) {
            return true;
        }
    }
    return mayHaveAttackRequirementStatics(game, library, livePlayers);
}

/// The restriction loop behind combatRestrictionIssues (judge off) and blockVerdict (ctx.judge on: only the statics
/// that bar a block, no must-block / goad / detain advice).
static QList<CombatIssue> restrictionPass(Context &ctx, const QList<CombatAttack> &attacks, bool blockersDeclared)
{
    Server_Game *game = ctx.game;
    const rules::CardScriptLibrary &library = ctx.library;
    if (!game->getAutomateCardEffects()) {
        return {};
    }
    const int activePlayer = game->getActivePlayer();
    const QList<Server_Player *> livePlayers = serverrules::livePlayers(game);
    if (ctx.requirementsOnly) {
        if (!mayHaveAttackRequirements(game, library, livePlayers)) {
            return {};
        }
        ctx.attackersConfirmed = game->getCombat().getAttackersConfirmed();
        ctx.unmetAtConfirm = game->getCombat().getAttackRequirementsAtConfirm();
    }
    // Attackers a static gives "must be blocked if able" / "all creatures able to block it do so" (player, card).
    QSet<QPair<int, int>> staticMustBeBlocked;
    QSet<QPair<int, int>> staticAllMustBlock;
    // `MustBeBlockedByAll:<valid>`: only the creatures the filter selects must block that attacker.
    struct BlockFilter
    {
        rules::ValidSelector selector;
        const Server_Card *source;
        int controllerId;
        const serverrules::EffectStaticSource *effect;
    };
    QHash<QPair<int, int>, QList<BlockFilter>> filteredAllMustBlock;
    // Attackers with an "if able" minimum blocker count, and those checks, run once all requirements are collected.
    QSet<QPair<int, int>> ifAbleCountAttackers;
    std::vector<std::function<void()>> deferredCounts;
    // Whether blocking @p a satisfies some block requirement on it (so it excuses a creature from another one).
    const auto attackerIsRequired = [&](const CombatAttack &a) {
        const QPair<int, int> key{a.attackerPlayerId, a.attackerCardId};
        if (staticMustBeBlocked.contains(key) || staticAllMustBlock.contains(key) ||
            filteredAllMustBlock.contains(key) || ifAbleCountAttackers.contains(key)) {
            return true;
        }
        const Server_Card *attacker = tableCard(game, a.attackerPlayerId, a.attackerCardId);
        if (!attacker) {
            return false;
        }
        for (const QString &keyword : combatKeywordsOf(library, attacker)) {
            if (keyword == QString::fromLatin1(rules::kPumpMustBeBlocked) ||
                keyword == QString::fromLatin1(rules::kPumpAllMustBlock) ||
                keyword.startsWith(QLatin1String("MustBeBlockedBy "))) {
                return true;
            }
        }
        return false;
    };

    // Keywords granted by statics the server couldn't fully evaluate (KW-S2b's `unknown`): the creature's
    // combat abilities may be incomplete, so say so once per creature.
    QSet<QPair<int, int>> reportedUnknown;
    const auto checkUnknown = [&](int playerId, int cardId) {
        const Server_Card *card = tableCard(game, playerId, cardId);
        if (!card || reportedUnknown.contains({playerId, cardId})) {
            return;
        }
        reportedUnknown.insert({playerId, cardId});
        bool unknown = false;
        combatKeywordsOf(library, card, &unknown);
        if (unknown) {
            ctx.add(playerId, cardId,
                    QStringLiteral(
                        "a static that grants keywords to %1 can't be evaluated; check its combat abilities by hand")
                        .arg(nameOf(card)));
        }
    };
    if (!ctx.judge && !ctx.requirementsOnly) {
        for (const CombatAttack &attack : attacks) {
            checkUnknown(attack.attackerPlayerId, attack.attackerCardId);
            for (const auto &[blockerPlayerId, blockerCardId] : attack.blockers) {
                checkUnknown(blockerPlayerId, blockerCardId);
            }
        }
    }

    // The statics of every face-up permanent, then those of each Effect that lasts until end of turn (FX-S1).
    std::optional<bool> typesMutable;
    QList<serverrules::EffectStaticSource> effectSources;
    const QList<Holder> holders = combatHolders(game, library, livePlayers, effectSources);
    // ATTACK-REQ (#4306): whether an attack is one a requirement asked for. An attack limit (Silent Arbiter) or
    // "only attack alone" is not met by an optional attacker when a required creature stayed home: CR 508.1d asks for
    // as many requirements as possible, so only other required attackers count against those limits here.
    QHash<int, QList<int>> goadersByCard;
    QSet<QPair<int, int>> requiredAttackers;
    if (!ctx.judge) {
        for (const auto &[goadedId, goaderId] : goadedCreatures(ctx, activePlayer)) {
            if (!goadersByCard[goadedId].contains(goaderId)) {
                goadersByCard[goadedId].append(goaderId);
            }
            requiredAttackers.insert({activePlayer, goadedId});
        }
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.targetPlayerId == activePlayer && (buff.goadedBy >= 0 || buff.mustAttackPlayerId >= 0)) {
                requiredAttackers.insert({buff.targetPlayerId, buff.targetCardId});
            }
        }
        if (!attacks.isEmpty()) {
            for (const Holder &holder : holders) {
                for (const rules::ScriptAbility &ability : holder.statics) {
                    const rules::CardFace *costFace = holder.fromEffect ? nullptr : holder.face;
                    const rules::CombatRestriction restriction =
                        costFace ? rules::CombatRestriction::parse(ability, costFace->svars)
                                 : rules::CombatRestriction::parse(ability);
                    if (restriction.kind != rules::CombatRestriction::MustAttack || !restriction.isSupported() ||
                        !extraGatesHold(ctx, restriction, holder.controller)) {
                        continue;
                    }
                    if (restriction.condition.conditional) {
                        const rules::CardFace *sourceFace =
                            holder.face ? holder.face : serverrules::faceOf(library, holder.source);
                        if (!typesMutable) {
                            typesMutable = serverrules::anyTypeChangingStatic(livePlayers, library);
                        }
                        const rules::BoardView board = serverrules::buildBoard(livePlayers, library, holder.controller,
                                                                               holder.source, *typesMutable);
                        if (restriction.condition.evaluate(restriction.condition.measure(
                                board, sourceFace ? sourceFace->svars : QMap<QString, QString>())) !=
                            rules::Match::Yes) {
                            continue;
                        }
                    }
                    const int sourceControllerId = holder.controller->getPlayerId();
                    for (const CombatAttack &attack : attacks) {
                        if (attack.attackerPlayerId != activePlayer) {
                            continue;
                        }
                        const Server_Card *attacker = tableCard(game, activePlayer, attack.attackerCardId);
                        if (attacker &&
                            matches(ctx, restriction.attacker, attacker, holder.source, activePlayer,
                                    sourceControllerId, holder.effect) &&
                            passesCardTests(ctx, restriction.cardTests, attacker, sourceControllerId)) {
                            requiredAttackers.insert({activePlayer, attacker->getId()});
                        }
                    }
                }
            }
        }
    }
    QList<CombatAttack> requiredAttacks;
    for (const CombatAttack &attack : attacks) {
        if (requiredAttackers.contains({attack.attackerPlayerId, attack.attackerCardId})) {
            requiredAttacks.append(attack);
        }
    }
    // "No more than N creatures can block each combat": how many more creatures the tightest such static lets block.
    // A creature that already blocks keeps its own place.
    QSet<QPair<int, int>> blockingNow;
    for (const CombatAttack &attack : attacks) {
        for (const auto &blocker : attack.blockers) {
            blockingNow.insert(blocker);
        }
    }
    std::optional<int> placesLeft;
    for (const Holder &holder : holders) {
        if (ctx.judge || ctx.requirementsOnly) {
            break;
        }
        for (const rules::ScriptAbility &ability : holder.statics) {
            if (ability.api != QLatin1String("BlockRestrict")) {
                continue;
            }
            const rules::BlockRestrict cap = rules::BlockRestrict::parse(ability);
            if (!cap.isSupported()) {
                continue;
            }
            const int controllerId = holder.controller->getPlayerId();
            const auto blockersOf = [&](int playerId) {
                int count = 0;
                for (const auto &[blockerPlayerId, blockerCardId] : blockingNow) {
                    count += blockerPlayerId == playerId ? 1 : 0;
                }
                return count;
            };
            if (cap.defender == rules::BlockRestrict::Opponent) {
                // "Each opponent can't block with more than N creatures": one cap per opponent.
                for (const Server_Player *player : serverrules::livePlayers(game)) {
                    const int playerId = player->getPlayerId();
                    if (playerId == controllerId) {
                        continue;
                    }
                    const int count = blockersOf(playerId);
                    if (count > cap.max) {
                        ctx.add(playerId, holder.source->getId(),
                                QStringLiteral("%1 creatures block but %2 lets no more than %3 block")
                                    .arg(count)
                                    .arg(nameOf(holder.source))
                                    .arg(cap.max));
                    }
                }
                continue;
            }
            const int count =
                cap.defender == rules::BlockRestrict::Controller ? blockersOf(controllerId) : int(blockingNow.size());
            const int left = cap.max - count;
            placesLeft = placesLeft ? qMin(*placesLeft, left) : left;
            if (left < 0) {
                ctx.add(controllerId, holder.source->getId(),
                        QStringLiteral("%1 creatures are blocking but %2 lets no more than %3 block")
                            .arg(count)
                            .arg(nameOf(holder.source))
                            .arg(cap.max));
            }
        }
    }
    // Whether the caps leave room for @p blocker to block (with a second creature when @p attacker has menace).
    const auto hasPlace = [&](const CombatAttack &attack, const Server_Card *attacker, int playerId, int cardId) {
        if (!placesLeft) {
            return true;
        }
        const bool pair =
            attack.blockers.isEmpty() && combatKeywordsOf(library, attacker).contains(QStringLiteral("Menace"));
        return *placesLeft + (blockingNow.contains({playerId, cardId}) ? 1 : 0) >= (pair ? 2 : 1);
    };
    {
        for (const Holder &holder : holders) {
            Server_Player *controller = holder.controller;
            const Server_Card *source = holder.source;
            const int controllerId = controller->getPlayerId();
            for (const rules::ScriptAbility &ability : holder.statics) {
                if (ctx.requirementsOnly && ability.api != QLatin1String("AttackRequirement")) {
                    const rules::CombatRestriction probe =
                        holder.fromEffect ? rules::CombatRestriction::parse(ability)
                                          : rules::CombatRestriction::parse(
                                                ability, holder.face ? holder.face->svars : QMap<QString, QString>());
                    if (probe.kind != rules::CombatRestriction::MustAttack &&
                        probe.kind != rules::CombatRestriction::PlayerMustAttack) {
                        continue;
                    }
                }
                if (ability.api == QLatin1String("AttackRestrict")) {
                    if (ctx.requirementsOnly) {
                        continue;
                    }
                    // ATTACK-RESTRICT: attackers past the Nth (declaration order) that this static counts are excess.
                    const rules::AttackRestrict cap = rules::AttackRestrict::parse(ability);
                    if (!cap.isSupported()) {
                        continue;
                    }
                    if (cap.condition.conditional) {
                        // "As long as CARDNAME is tapped ...": judged now, from the board.
                        const rules::CardFace *gateFace =
                            holder.face ? holder.face : serverrules::faceOf(library, source);
                        if (!gateFace || !cap.condition.unmeasurable(gateFace->svars).isEmpty()) {
                            continue;
                        }
                        if (!typesMutable) {
                            typesMutable = serverrules::anyTypeChangingStatic(livePlayers, library);
                        }
                        const rules::BoardView board =
                            serverrules::buildBoard(livePlayers, library, controller, source, *typesMutable);
                        if (cap.condition.evaluate(cap.condition.measure(board, gateFace->svars)) !=
                            rules::Match::Yes) {
                            continue;
                        }
                    }
                    int counted = 0;
                    for (const CombatAttack &attack : attacks) {
                        const bool counts =
                            cap.defender == rules::AttackRestrict::AnyDefender ||
                            (cap.defender == rules::AttackRestrict::Controller &&
                             attack.defenderPlayerId == controllerId && attack.defenderCardId == -1) ||
                            (cap.defender == rules::AttackRestrict::SourcePermanent &&
                             attack.defenderPlayerId == controllerId && attack.defenderCardId == source->getId());
                        if (!counts || ++counted <= cap.max) {
                            continue;
                        }
                        const Server_Card *attacker = tableCard(game, attack.attackerPlayerId, attack.attackerCardId);
                        if (attacker) {
                            ctx.attackBarred.insert({attack.attackerPlayerId, attack.attackerCardId});
                            ctx.add(attack.attackerPlayerId, attack.attackerCardId,
                                    QStringLiteral("%1 can't attack because of %2 (no more than %3 can attack)")
                                        .arg(nameOf(attacker), nameOf(source))
                                        .arg(cap.max));
                        }
                    }
                    continue;
                }
                if (ability.api == QLatin1String("AttackRequirement")) {
                    // ATTACK-REQUIREMENT: "if a <ValidCard> creature attacks, each <ValidAttacker> creature attacks
                    // if able" (Ekundu Cyclops, Magnetic Web, Viashino Bey). Advisory like MustAttack: the declared
                    // attacks are checked and the missing creature is reported.
                    const rules::AttackRequirement requirement = rules::AttackRequirement::parse(ability);
                    if (ctx.judge || attacks.isEmpty()) {
                        continue;
                    }
                    if (!requirement.isSupported()) {
                        ctx.unsure = true;
                        ctx.add(controllerId, source->getId(),
                                QStringLiteral("%1 has an AttackRequirement static the server can't evaluate; apply "
                                               "it by hand")
                                    .arg(nameOf(source)));
                        continue;
                    }
                    if (controllerId != activePlayer) {
                        continue; // only the attacking player's own creatures can be made to attack
                    }
                    if (requirement.condition.conditional) {
                        const rules::CardFace *sourceFace =
                            holder.face ? holder.face : serverrules::faceOf(library, source);
                        if (!typesMutable) {
                            typesMutable = serverrules::anyTypeChangingStatic(livePlayers, library);
                        }
                        const rules::BoardView board =
                            serverrules::buildBoard(livePlayers, library, controller, source, *typesMutable);
                        const rules::Match gate = requirement.condition.evaluate(requirement.condition.measure(
                            board, sourceFace ? sourceFace->svars : QMap<QString, QString>()));
                        if (gate == rules::Match::Unknown) {
                            ctx.unsure = true;
                            ctx.add(controllerId, source->getId(),
                                    QStringLiteral("%1 has an AttackRequirement static whose condition can't be "
                                                   "evaluated now; apply it by hand")
                                        .arg(nameOf(source)));
                            continue;
                        }
                        if (gate == rules::Match::No) {
                            continue;
                        }
                    }
                    QSet<QPair<int, int>> declared;
                    bool triggered = false;
                    for (const CombatAttack &attack : attacks) {
                        declared.insert({attack.attackerPlayerId, attack.attackerCardId});
                        const Server_Card *attacker = tableCard(game, attack.attackerPlayerId, attack.attackerCardId);
                        triggered =
                            triggered || (attacker && matches(ctx, requirement.ifAttacks, attacker, source,
                                                              attack.attackerPlayerId, controllerId, holder.effect));
                    }
                    if (!triggered) {
                        continue;
                    }
                    const Server_Player *candidatePlayer =
                        qobject_cast<Server_Player *>(game->getPlayers().value(activePlayer, nullptr));
                    const Server_CardZone *candidateTable =
                        candidatePlayer ? candidatePlayer->getZones().value(ZoneNames::TABLE) : nullptr;
                    if (!candidateTable) {
                        continue;
                    }
                    for (const Server_Card *candidate : candidateTable->getCards()) {
                        if (!serverrules::exists(candidate) || candidate->getFaceDown() ||
                            declared.contains({activePlayer, candidate->getId()}) ||
                            (ctx.attackersConfirmed &&
                             !ctx.unmetAtConfirm.contains({activePlayer, candidate->getId()})) ||
                            !matches(ctx, requirement.mustAttack, candidate, source, activePlayer, controllerId,
                                     holder.effect)) {
                            continue;
                        }
                        const rules::Match able = ableToAttack(game, library, candidate, activePlayer, requiredAttacks);
                        if (able == rules::Match::No) {
                            continue;
                        }
                        ctx.add(activePlayer, candidate->getId(),
                                able == rules::Match::Unknown
                                    ? QStringLiteral("%1 must also attack if able because of %2; check by hand "
                                                     "whether it can attack")
                                          .arg(nameOf(candidate), nameOf(source))
                                    : QStringLiteral("%1 must also attack if able because of %2")
                                          .arg(nameOf(candidate), nameOf(source)));
                    }
                    continue;
                }
                const rules::CardFace *costFace = holder.fromEffect ? nullptr : holder.face;
                const rules::CombatRestriction restriction =
                    costFace ? rules::CombatRestriction::parse(ability, costFace->svars)
                             : rules::CombatRestriction::parse(ability);
                if (ctx.requirementsOnly && restriction.kind != rules::CombatRestriction::MustAttack &&
                    restriction.kind != rules::CombatRestriction::PlayerMustAttack) {
                    continue;
                }
                if (restriction.kind != rules::CombatRestriction::None && !restriction.isSupported()) {
                    if (holder.fromEffect) {
                        continue; // the Effect handler never takes such a static; it is not on the battlefield to name
                    }
                    // A condition, Target$ or other detail the server can't evaluate: never applied, shown as manual.
                    ctx.unsure = true;
                    const bool requirementKind = restriction.kind == rules::CombatRestriction::MustAttack ||
                                                 restriction.kind == rules::CombatRestriction::PlayerMustAttack;
                    if ((!attacks.isEmpty() || (ctx.requirementsOnly && requirementKind)) &&
                        restriction.kind != rules::CombatRestriction::IgnoreDefender) {
                        ctx.add(controllerId, source->getId(),
                                QStringLiteral("%1 has a %2 static the server can't evaluate; apply it by hand")
                                    .arg(nameOf(source), ability.api));
                    }
                    continue;
                }
                // CombatDamageToughness restricts no declaration: the damage plan reads it. Declares only changes who
                // declares (declarationController), never what is legal.
                if (restriction.kind == rules::CombatRestriction::PlayerMustAttack) {
                    // "Each opponent must attack with at least one creature each combat if able" (and, with
                    // `MustAttack$ You,Planeswalker.YouCtrl`, at least one of them attacks the controller or their
                    // planeswalkers). Advisory: reported when nobody qualifying attacked though one creature could.
                    if (ctx.judge || activePlayer == controllerId) {
                        continue;
                    }
                    bool satisfied = false;
                    QSet<QPair<int, int>> declaredNow;
                    for (const CombatAttack &attack : attacks) {
                        if (attack.attackerPlayerId != activePlayer) {
                            continue;
                        }
                        declaredNow.insert({activePlayer, attack.attackerCardId});
                        bool hitsRequired = restriction.defenderMask == rules::CombatRestriction::AnyDefender;
                        if (!hitsRequired && attack.defenderPlayerId == controllerId) {
                            // The controller or a planeswalker they control, not a battle.
                            const Server_Player *defendingPlayer = qobject_cast<Server_Player *>(
                                game->getPlayers().value(attack.defenderPlayerId, nullptr));
                            Server_CardZone *defendingTable =
                                defendingPlayer ? defendingPlayer->getZones().value(ZoneNames::TABLE) : nullptr;
                            const Server_Card *target = attack.defenderCardId >= 0 && defendingTable
                                                            ? defendingTable->getCard(attack.defenderCardId)
                                                            : nullptr;
                            hitsRequired = attack.defenderCardId < 0 ||
                                           (target && serverrules::factsOf(library, target, true, true)
                                                          .types.contains(QStringLiteral("Planeswalker")));
                        }
                        satisfied = satisfied || hitsRequired;
                    }
                    if (satisfied) {
                        continue;
                    }
                    const Server_Player *activeOwner =
                        qobject_cast<Server_Player *>(game->getPlayers().value(activePlayer, nullptr));
                    const Server_CardZone *activeTable =
                        activeOwner ? activeOwner->getZones().value(ZoneNames::TABLE) : nullptr;
                    for (const Server_Card *candidate :
                         activeTable ? activeTable->getCards() : QList<Server_Card *>()) {
                        const rules::CardFacts facts = serverrules::factsOf(library, candidate, true, true);
                        // A creature declared against someone else is tapped now, but could have attacked the
                        // controller.
                        const bool declared = declaredNow.contains({activePlayer, candidate->getId()});
                        const int mustDefender =
                            restriction.defenderMask == rules::CombatRestriction::AnyDefender ? -1 : controllerId;
                        // With no required defender any opponent will do: a static that helps against one counts.
                        const auto againstSomeDefender = [&](const auto &helps) {
                            if (mustDefender >= 0) {
                                return helps(mustDefender);
                            }
                            for (const Server_Player *opponent : serverrules::livePlayers(game)) {
                                if (opponent->getPlayerId() != activePlayer && helps(opponent->getPlayerId())) {
                                    return true;
                                }
                            }
                            return false;
                        };
                        bool keywordUnknown = false;
                        const auto candidateKeywords = combatKeywordsOf(library, candidate, &keywordUnknown);
                        if ((!declared && candidate->getTapped()) || candidate->getFaceDown() || !facts.typesKnown ||
                            !facts.types.contains(QStringLiteral("Creature")) ||
                            candidateKeywords.contains(QString::fromLatin1(rules::kPumpCantAttack)) ||
                            isDetained(game, activePlayer, candidate) ||
                            (candidateKeywords.contains(QStringLiteral("Defender")) &&
                             !againstSomeDefender([&](int defenderId) {
                                 return combatIgnoresDefender(game, library, candidate, activePlayer, defenderId);
                             })) ||
                            (candidate->getSummoningSick() && !candidateKeywords.contains(QStringLiteral("Haste")) &&
                             !againstSomeDefender([&](int defenderId) {
                                 return combatAttacksAsThoughHaste(game, library, candidate, activePlayer, defenderId);
                             }))) {
                            continue;
                        }
                        if (ctx.attackersConfirmed && !declared &&
                            !ctx.unmetAtConfirm.contains({activePlayer, candidate->getId()})) {
                            continue;
                        }
                        bool barredUnknown = false;
                        if (attackBarredEverywhere(game, library, candidate, -1, mustDefender, mustDefender >= 0,
                                                   &barredUnknown, &requiredAttacks)) {
                            continue;
                        }
                        const bool ableUnknown = keywordUnknown || barredUnknown || facts.typesMutable;
                        ctx.add(
                            activePlayer, candidate->getId(),
                            ableUnknown
                                ? QStringLiteral("%1 must attack if able because of %2 (at least one creature "
                                                 "must); check by hand whether it can attack")
                                      .arg(nameOf(candidate), nameOf(source))
                                : QStringLiteral("%1 must attack if able because of %2 (at least one creature must)")
                                      .arg(nameOf(candidate), nameOf(source)));
                        break;
                    }
                    continue;
                }
                if (restriction.kind == rules::CombatRestriction::HasteAttack ||
                    restriction.kind == rules::CombatRestriction::BlockTapped ||
                    restriction.kind == rules::CombatRestriction::ReachBlock) {
                    continue; // read where the attack or block is judged (combatAttacksAsThoughHaste ...)
                }
                if (!restriction.isSupported() || restriction.kind == rules::CombatRestriction::ToughnessDamage ||
                    restriction.kind == rules::CombatRestriction::NegativePowerDamage ||
                    restriction.kind == rules::CombatRestriction::NoCombatDamage ||
                    restriction.kind == rules::CombatRestriction::AssignUnblocked ||
                    restriction.kind == rules::CombatRestriction::Declares) {
                    continue;
                }
                if (!extraGatesHold(ctx, restriction, controller)) {
                    continue;
                }
                // COMBAT-REQS-2: "as long as defending player controls ..." is judged per attack, not once.
                const bool perAttackGate = restriction.kind == rules::CombatRestriction::CantBeBlocked &&
                                           restriction.condition.hasPresence &&
                                           restriction.condition.presentSelector.usesDefender();
                if (restriction.condition.conditional && !perAttackGate) {
                    const rules::CardFace *sourceFace =
                        holder.face ? holder.face : serverrules::faceOf(library, source);
                    if (!typesMutable) {
                        typesMutable = serverrules::anyTypeChangingStatic(livePlayers, library);
                    }
                    const rules::BoardView board =
                        serverrules::buildBoard(livePlayers, library, controller, source, *typesMutable);
                    const rules::Match gate = restriction.condition.evaluate(restriction.condition.measure(
                        board, sourceFace ? sourceFace->svars : QMap<QString, QString>()));
                    if (gate == rules::Match::Unknown) {
                        ctx.unsure = true;
                        if (!holder.fromEffect && (!attacks.isEmpty() || ctx.requirementsOnly)) {
                            ctx.add(controllerId, source->getId(),
                                    QStringLiteral(
                                        "%1 has a %2 static whose condition can't be evaluated now; apply it by hand")
                                        .arg(nameOf(source), ability.api));
                        }
                        continue;
                    }
                    if (gate == rules::Match::No) {
                        continue;
                    }
                }
                using R = rules::CombatRestriction;
                ctx.xValue.reset();
                const rules::CardFace *relativeFace = nullptr;
                if (!restriction.relativeVar.isEmpty()) {
                    relativeFace = holder.face ? holder.face : serverrules::faceOf(library, source);
                    if (!relativeFace || !restriction.unreadableX(relativeFace->svars).isEmpty()) {
                        continue;
                    }
                }
                if (restriction.attacker.usesX() || restriction.blocker.usesX()) {
                    const rules::CardFace *xFace = holder.face ? holder.face : serverrules::faceOf(library, source);
                    if (!xFace || !restriction.unreadableX(xFace->svars).isEmpty()) {
                        continue;
                    }
                    const QString xName =
                        restriction.attacker.usesX() ? restriction.attacker.xVar : restriction.blocker.xVar;
                    if (xFace->svars.value(xName).trimmed() == QLatin1String(R::HandSizeX)) {
                        ctx.xValue = zoneSize(controller, ZoneNames::HAND);
                    } else if (xFace->svars.value(xName).trimmed().startsWith(QLatin1String("Count$Valid "))) {
                        if (!typesMutable) {
                            typesMutable = serverrules::anyTypeChangingStatic(livePlayers, library);
                        }
                        ctx.xValue = rules::CountExpr::parseAmount(xName, xFace->svars)
                                         .evaluate(serverrules::buildBoard(livePlayers, library, controller, source,
                                                                           *typesMutable));
                    } else if (xName == QLatin1String("ChosenNumber") ||
                               xFace->svars.value(xName).trimmed() == QLatin1String("Count$ChosenNumber")) {
                        // `X:Count$ChosenNumber` / `cmcEQChosen`: the number the Effect stamped with
                        // `SetChosenNumber$`.
                        if (holder.fromEffect && holder.effect && holder.effect->chosenNumber) {
                            ctx.xValue = *holder.effect->chosenNumber;
                        }
                    } else if (const rules::CardFacts own =
                                   serverrules::factsOf(library, source, true, true, false, source);
                               own.powerKnown) {
                        ctx.xValue = own.power;
                    }
                }
                // A counted cost (`Cost$ Y`): how much mana it comes to now. Zero asks for nothing.
                QString costText = describeCost(restriction.cost);
                if (!restriction.costVar.isEmpty() && holder.fromEffect && holder.effect &&
                    holder.effect->chosenNumber) {
                    // `Cost$ XChosen`: the number the Effect stamped with `SetChosenNumber$`.
                    if (*holder.effect->chosenNumber <= 0) {
                        continue;
                    }
                    costText = QStringLiteral("{%1}").arg(*holder.effect->chosenNumber);
                } else if (!restriction.costVar.isEmpty() && costFace && !restriction.costFromAttacker) {
                    if (!typesMutable) {
                        typesMutable = serverrules::anyTypeChangingStatic(livePlayers, library);
                    }
                    rules::BoardView board =
                        serverrules::buildBoard(livePlayers, library, controller, source, *typesMutable);
                    if (const rules::CardFacts own = serverrules::factsOf(library, source, true, true);
                        own.countersKnown) {
                        board.sourceCounters = own.counters;
                    }
                    const bool handSize =
                        costFace->svars.value(restriction.costVar).trimmed() == QLatin1String(R::HandSizeX);
                    const std::optional<int> amount =
                        handSize ? std::optional<int>(zoneSize(controller, ZoneNames::HAND))
                                 : rules::CountExpr::parseAmount(restriction.costVar, costFace->svars).evaluate(board);
                    if (amount && *amount <= 0) {
                        continue;
                    }
                    costText = amount ? QStringLiteral("{%1}").arg(*amount) : QStringLiteral("the cost");
                }
                QSet<QPair<int, int>> charged;           // one payment per blocking creature, however many it blocks
                QSet<QPair<int, int>> declaredAttackers; // distinct creatures attacking, for "can only attack alone"
                for (const CombatAttack &attack : attacks) {
                    declaredAttackers.insert({attack.attackerPlayerId, attack.attackerCardId});
                }
                const int attackerCount = int(declaredAttackers.size());
                QSet<QPair<int, int>> declaredBlockers; // distinct creatures blocking, for "can't block alone"
                for (const CombatAttack &attack : attacks) {
                    for (const auto &blocker : attack.blockers) {
                        declaredBlockers.insert(blocker);
                    }
                }
                QSet<QPair<int, int>> companionReported;
                // Whether the creatures declared with @p self (attacking or blocking) satisfy a NeedsCompanions
                // restriction: enough others matching its selector, one of them with greater power if it says so.
                const auto companionsMet = [&](const Server_Card *self, int selfPlayerId,
                                               const QSet<QPair<int, int>> &declared) {
                    int others = 0;
                    bool greater = !restriction.greaterPower;
                    const rules::CardFacts selfFacts = serverrules::factsOf(library, self, true, true);
                    for (const auto &[otherPlayerId, otherCardId] : declared) {
                        // Only creatures declared by the same player count (CR 509.1a / 802.4a).
                        const Server_Card *other =
                            otherPlayerId == selfPlayerId ? tableCard(game, otherPlayerId, otherCardId) : nullptr;
                        if (!other || other == self ||
                            !matches(ctx, restriction.companionSelector, other, source, otherPlayerId, controllerId,
                                     holder.effect)) {
                            continue;
                        }
                        ++others;
                        const rules::CardFacts otherFacts = serverrules::factsOf(library, other, true, false);
                        greater = greater || !selfFacts.powerKnown || !otherFacts.powerKnown ||
                                  otherFacts.power > selfFacts.power;
                    }
                    return others >= restriction.companionCount && greater;
                };
                for (const CombatAttack &attack : attacks) {
                    const Server_Card *attacker = tableCard(game, attack.attackerPlayerId, attack.attackerCardId);
                    const bool attackerMatches = attacker && restriction.kind != R::CantBlock &&
                                                 restriction.kind != R::MustAttack &&
                                                 restriction.kind != R::MustBlock &&
                                                 matches(ctx, restriction.attacker, attacker, source,
                                                         attack.attackerPlayerId, controllerId, holder.effect) &&
                                                 passesCardTests(ctx, restriction.cardTests, attacker, controllerId);
                    switch (restriction.kind) {
                        case R::CantAttack:
                            if (attackerMatches &&
                                defenderMatches(ctx, restriction, attack, controllerId, source, holder.effect) &&
                                (!restriction.defenderNotNearestChosen ||
                                 defenderNotNearestChosen(ctx, attack, source)) &&
                                !unlessDefenderAllows(ctx, restriction, attack, controller, source)) {
                                ctx.attackBarred.insert({attack.attackerPlayerId, attack.attackerCardId});
                                ctx.add(attack.attackerPlayerId, attack.attackerCardId,
                                        QStringLiteral("%1 can't attack because of %2")
                                            .arg(nameOf(attacker), nameOf(source)));
                            }
                            if (restriction.alsoCantBlock) {
                                // `CantAttack,CantBlock`: the same creatures can't block either.
                                for (const auto &[blockerPlayerId, blockerCardId] : attack.blockers) {
                                    const Server_Card *blocker = tableCard(game, blockerPlayerId, blockerCardId);
                                    if (blocker &&
                                        matches(ctx, restriction.blocker, blocker, source, blockerPlayerId,
                                                controllerId, holder.effect) &&
                                        passesCardTests(ctx, restriction.cardTests, blocker, controllerId)) {
                                        ctx.banBlock(blockerPlayerId, blockerCardId,
                                                     QStringLiteral("%1 can't block because of %2")
                                                         .arg(nameOf(blocker), nameOf(source)));
                                    }
                                }
                            }
                            break;
                        case R::AttackCost:
                            if (attackerMatches &&
                                defenderMatches(ctx, restriction, attack, controllerId, source, holder.effect)) {
                                QString text = costText;
                                if (restriction.costFromAttacker) {
                                    // `RememberingAttacker$ True`: each attacker pays for its own counters.
                                    const rules::CardFacts own = serverrules::factsOf(library, attacker, true, true);
                                    QString kind =
                                        costFace ? costFace->svars.value(restriction.costVar).trimmed() : QString();
                                    kind = kind.mid(kind.lastIndexOf(QLatin1Char('.')) + 1).toUpper();
                                    if (kind == QLatin1String("+1/+1")) {
                                        kind = QStringLiteral("P1P1");
                                    } else if (kind == QLatin1String("-1/-1")) {
                                        kind = QStringLiteral("M1M1");
                                    }
                                    int amount = 0;
                                    if (own.countersKnown) {
                                        if (kind == QLatin1String("ALL")) {
                                            for (int n : own.counters) {
                                                amount += n;
                                            }
                                        } else {
                                            amount = own.counters.value(kind, 0);
                                        }
                                    }
                                    if (own.countersKnown && amount <= 0) {
                                        break; // zero asks for nothing
                                    }
                                    if (own.countersKnown) {
                                        text = QStringLiteral("{%1}").arg(amount);
                                    } // a counter the server doesn't know by name: the cost stays as written
                                }
                                ctx.attackBarred.insert({attack.attackerPlayerId, attack.attackerCardId});
                                ctx.add(attack.attackerPlayerId, attack.attackerCardId,
                                        QStringLiteral("pay %1 to attack with %2 (%3)")
                                            .arg(text, nameOf(attacker), nameOf(source)));
                            }
                            break;
                        case R::BlockCost:
                            for (const auto &[blockerPlayerId, blockerCardId] : attack.blockers) {
                                const Server_Card *blocker =
                                    attackerMatches ? tableCard(game, blockerPlayerId, blockerCardId) : nullptr;
                                if (!blocker || charged.contains({blockerPlayerId, blockerCardId}) ||
                                    !matches(ctx, restriction.blocker, blocker, source, blockerPlayerId, controllerId,
                                             holder.effect)) {
                                    continue;
                                }
                                charged.insert({blockerPlayerId, blockerCardId});
                                ctx.needsPayment = true;
                                ctx.add(blockerPlayerId, blockerCardId,
                                        QStringLiteral("pay %1 to block with %2 (%3)")
                                            .arg(costText, nameOf(blocker), nameOf(source)));
                            }
                            break;
                        case R::OnlyAttackAlone:
                            // HIDDEN-KW: "can only attack alone": another declared attacker bars this one.
                            if (attackerMatches && attackerCount > 1) {
                                ctx.attackBarred.insert({attack.attackerPlayerId, attack.attackerCardId});
                                ctx.add(attack.attackerPlayerId, attack.attackerCardId,
                                        QStringLiteral("%1 can only attack alone because of %2")
                                            .arg(nameOf(attacker), nameOf(source)));
                            }
                            break;
                        case R::NeedsCompanions:
                            // HIDDEN-KW: "can't attack alone" / "unless at least two other creatures attack" / "unless
                            // a creature with greater power also attacks": the others declared in the same declaration.
                            if (restriction.needsAttackCompanions && attackerMatches &&
                                !companionsMet(attacker, attack.attackerPlayerId, declaredAttackers)) {
                                ctx.attackBarred.insert({attack.attackerPlayerId, attack.attackerCardId});
                                ctx.add(attack.attackerPlayerId, attack.attackerCardId,
                                        QStringLiteral("%1 can't attack without enough other attackers because of %2")
                                            .arg(nameOf(attacker), nameOf(source)));
                            }
                            if (restriction.needsBlockCompanions) {
                                for (const auto &[blockerPlayerId, blockerCardId] : attack.blockers) {
                                    const Server_Card *blocker = tableCard(game, blockerPlayerId, blockerCardId);
                                    if (blocker && !companionReported.contains({blockerPlayerId, blockerCardId}) &&
                                        matches(ctx, restriction.blocker, blocker, source, blockerPlayerId,
                                                controllerId, holder.effect) &&
                                        !companionsMet(blocker, blockerPlayerId, declaredBlockers)) {
                                        companionReported.insert({blockerPlayerId, blockerCardId});
                                        // Advisory only: judging one block (judgeBlock) sees a lone blocker, so
                                        // this must not make the block illegal (declareBlocker validates one at a
                                        // time).
                                        ctx.add(blockerPlayerId, blockerCardId,
                                                QStringLiteral("%1 can't block without enough other blockers "
                                                               "because of %2")
                                                    .arg(nameOf(blocker), nameOf(source)));
                                    }
                                }
                            }
                            break;
                        case R::MustBeBlocked:
                        case R::AllMustBlock:
                            if (attackerMatches && restriction.kind == R::AllMustBlock &&
                                restriction.hasBlockerFilter) {
                                filteredAllMustBlock[{attack.attackerPlayerId, attack.attackerCardId}].append(
                                    {restriction.blocker, source, controllerId, holder.effect});
                            } else if (attackerMatches) {
                                (restriction.kind == R::AllMustBlock ? staticAllMustBlock : staticMustBeBlocked)
                                    .insert({attack.attackerPlayerId, attack.attackerCardId});
                            }
                            break;
                        case R::CantBeBlocked:
                            if (attackerMatches && perAttackGate) {
                                if (!typesMutable) {
                                    typesMutable = serverrules::anyTypeChangingStatic(livePlayers, library);
                                }
                                rules::BoardView board =
                                    serverrules::buildBoard(livePlayers, library, controller, source, *typesMutable);
                                for (int i = 0; i < board.battlefield.size(); ++i) {
                                    board.battlefield[i].defenderKnown = true;
                                    board.battlefield[i].defenderCtrl =
                                        board.battlefieldControllers.value(i) == attack.defenderPlayerId;
                                }
                                const rules::CardFace *gateFace =
                                    holder.face ? holder.face : serverrules::faceOf(library, source);
                                const rules::Match gate = restriction.condition.evaluate(restriction.condition.measure(
                                    board, gateFace ? gateFace->svars : QMap<QString, QString>()));
                                ctx.unsure = ctx.unsure || gate == rules::Match::Unknown;
                                if (gate == rules::Match::Unknown && !holder.fromEffect) {
                                    ctx.add(controllerId, source->getId(),
                                            QStringLiteral("%1 has a %2 static whose condition can't be evaluated now; "
                                                           "apply it by hand")
                                                .arg(nameOf(source), ability.api));
                                }
                                if (gate != rules::Match::Yes) {
                                    break;
                                }
                            }
                            if (attackerMatches) {
                                for (const auto &[blockerPlayerId, blockerCardId] : attack.blockers) {
                                    const Server_Card *blocker = tableCard(game, blockerPlayerId, blockerCardId);
                                    if (blocker &&
                                        matches(ctx, restriction.blocker, blocker, source, blockerPlayerId,
                                                controllerId, holder.effect) &&
                                        passesCardTests(ctx, restriction.blockerTests, blocker, controllerId, source) &&
                                        (!relativeFace ||
                                         relativeHolds(ctx, restriction, *relativeFace, attacker, blocker))) {
                                        ctx.banBlock(blockerPlayerId, blockerCardId,
                                                     QStringLiteral("%1 can't block %2 because of %3")
                                                         .arg(nameOf(blocker), nameOf(attacker), nameOf(source)));
                                    }
                                }
                            }
                            break;
                        case R::CantBlock:
                            for (const auto &[blockerPlayerId, blockerCardId] : attack.blockers) {
                                const Server_Card *blocker = tableCard(game, blockerPlayerId, blockerCardId);
                                if (blocker &&
                                    matches(ctx, restriction.blocker, blocker, source, blockerPlayerId, controllerId,
                                            holder.effect) &&
                                    passesCardTests(ctx, restriction.cardTests, blocker, controllerId)) {
                                    ctx.banBlock(blockerPlayerId, blockerCardId,
                                                 QStringLiteral("%1 can't block because of %2")
                                                     .arg(nameOf(blocker), nameOf(source)));
                                }
                            }
                            break;
                        case R::BlockerCount: {
                            if (restriction.minAll) {
                                // `Min$ All`: every creature able to block it does so (Tromokratis).
                                if (attackerMatches) {
                                    staticAllMustBlock.insert({attack.attackerPlayerId, attack.attackerCardId});
                                }
                                break;
                            }
                            const bool declaring =
                                blockersDeclared || game->getActivePhase() == combat::DECLARE_BLOCKERS_PHASE;
                            const bool deferred =
                                restriction.ifAble && attackerMatches && declaring && restriction.hasMin;
                            // A minimum "if able" can only be judged once every requirement on every attacker is
                            // known (CR 509.1c), so it runs after the holders loop.
                            const auto evaluate = [&, attackPtr = &attack, attacker, source, restriction,
                                                   attackerMatches, declaring](bool judgeAble) {
                                const CombatAttack &attack = *attackPtr;
                                const int count = int(attack.blockers.size());
                                int possible = count;
                                if (judgeAble && count < restriction.minBlockers) {
                                    QSet<QPair<int, int>> blockingNow;
                                    // Blocking another attacker that must itself be blocked excuses a creature;
                                    // blocking an unrequired attacker does not.
                                    QSet<QPair<int, int>> blockingRequired;
                                    for (const CombatAttack &a : attacks) {
                                        for (const auto &b : a.blockers) {
                                            blockingNow.insert(b);
                                            if (&a != &attack && attackerIsRequired(a)) {
                                                blockingRequired.insert(b);
                                            }
                                        }
                                    }
                                    auto *defendingPlayer = qobject_cast<Server_Player *>(
                                        game->getPlayers().value(attack.defenderPlayerId, nullptr));
                                    for (const Server_Card *candidate : defendingPlayer
                                                                            ? serverrules::permanentsOf(defendingPlayer)
                                                                            : QList<Server_Card *>()) {
                                        if (!attack.blockers.contains({attack.defenderPlayerId, candidate->getId()}) &&
                                            !blockingRequired.contains({attack.defenderPlayerId, candidate->getId()}) &&
                                            ableToBlock(game, library, attack, attacker, candidate,
                                                        attack.defenderPlayerId, blockingRequired)) {
                                            ++possible;
                                        }
                                    }
                                }
                                if (attackerMatches &&
                                    (restriction.ifAble ? declaring : blockersDeclared && count > 0) &&
                                    (!restriction.ifAble || !restriction.hasMin ||
                                     possible >= restriction.minBlockers) &&
                                    ((restriction.hasMin && count < restriction.minBlockers) ||
                                     (restriction.hasMax && count > restriction.maxBlockers))) {
                                    ctx.add(attack.attackerPlayerId, attack.attackerCardId,
                                            QStringLiteral("%1 is blocked by %2 creature(s) but %3 needs %4")
                                                .arg(nameOf(attacker))
                                                .arg(count)
                                                .arg(nameOf(source))
                                                .arg(restriction.hasMin && restriction.hasMax
                                                         ? QStringLiteral("%1 to %2")
                                                               .arg(restriction.minBlockers)
                                                               .arg(restriction.maxBlockers)
                                                     : restriction.hasMin
                                                         ? QStringLiteral("at least %1").arg(restriction.minBlockers)
                                                         : QStringLiteral("at most %1").arg(restriction.maxBlockers)));
                                }
                            };
                            if (deferred) {
                                ifAbleCountAttackers.insert({attack.attackerPlayerId, attack.attackerCardId});
                                deferredCounts.push_back([evaluate] { evaluate(true); });
                            } else {
                                evaluate(false);
                            }
                            break;
                        }
                        default:
                            break;
                    }
                }

                if (restriction.kind == R::MustBlock && !ctx.judge &&
                    (blockersDeclared || game->getActivePhase() == combat::DECLARE_BLOCKERS_PHASE)) {
                    // COMBAT-REQS: "blocks each combat if able". A matching untapped creature of a player being
                    // attacked that blocks nothing, while it could block one of the attackers, is reported.
                    QSet<QPair<int, int>> blocking;
                    for (const CombatAttack &attack : attacks) {
                        for (const auto &blocker : attack.blockers) {
                            blocking.insert(blocker);
                        }
                    }
                    for (Server_Player *candidatePlayer : serverrules::livePlayers(game)) {
                        const int candidateId = candidatePlayer->getPlayerId();
                        const Server_CardZone *candidateTable = candidatePlayer->getZones().value(ZoneNames::TABLE);
                        if (candidateId == activePlayer || !candidateTable) {
                            continue;
                        }
                        for (const Server_Card *candidate : serverrules::permanentsOf(candidatePlayer)) {
                            if ((candidate->getTapped() &&
                                 !combatBlocksAsThoughUntapped(game, library, candidate, candidateId)) ||
                                candidate->getFaceDown() || blocking.contains({candidateId, candidate->getId()}) ||
                                !matches(ctx, restriction.blocker, candidate, source, candidateId, controllerId,
                                         holder.effect)) {
                                continue;
                            }
                            bool able = false;
                            for (const CombatAttack &attack : attacks) {
                                const Server_Card *attacker =
                                    tableCard(game, attack.attackerPlayerId, attack.attackerCardId);
                                able = able || (attack.defenderPlayerId == candidateId && attacker &&
                                                canBeMadeToBlock(game, library, attack, attacker, candidate) &&
                                                hasPlace(attack, attacker, candidateId, candidate->getId()) &&
                                                menaceHasPartner(game, library, attack, attacker, candidate,
                                                                 candidateId, blocking));
                            }
                            if (able) {
                                ctx.add(candidateId, candidate->getId(),
                                        QStringLiteral("%1 must block if able because of %2")
                                            .arg(nameOf(candidate), nameOf(source)));
                            }
                        }
                    }
                }

                if (restriction.kind == R::MustAttack && !ctx.judge) {
                    QSet<QPair<int, int>> declared;
                    for (const CombatAttack &attack : attacks) {
                        declared.insert({attack.attackerPlayerId, attack.attackerCardId});
                        // "attacks you if able": a matching attacker declared against anything else is reported.
                        const bool elsewhere =
                            attack.attackerPlayerId == activePlayer &&
                            missesRequiredDefender(ctx, restriction, attack, controllerId, source, holder.effect);
                        const Server_Card *attacker =
                            elsewhere ? tableCard(game, activePlayer, attack.attackerCardId) : nullptr;
                        if (attacker && matches(ctx, restriction.attacker, attacker, source, activePlayer, controllerId,
                                                holder.effect)) {
                            ctx.add(activePlayer, attacker->getId(),
                                    mustAttackReason(restriction).arg(nameOf(attacker), nameOf(source)));
                        }
                    }
                    // "attack this planeswalker / that player" asks nothing once there is no such player to attack, and
                    // a `Secondary$` "other than you" line leaves the "attacks if able" report to its companion.
                    if (restriction.defenderMask == R::SourcePermanent ||
                        restriction.defenderMask == R::EnchantedController) {
                        const int wanted = requiredDefender(ctx, restriction, source);
                        if (wanted < 0 || wanted == activePlayer) {
                            continue;
                        }
                    }
                    if (restriction.defenderMask == R::OtherPlayer && ability.has(QStringLiteral("Secondary"))) {
                        continue;
                    }
                    // "attack you if able" asks nothing of your own creatures (Taunt aimed at yourself).
                    if (restriction.defenderMask == R::ControllerPlayer && controllerId == activePlayer) {
                        continue;
                    }
                    for (Server_Player *candidatePlayer : serverrules::livePlayers(game)) {
                        if (candidatePlayer->getPlayerId() != activePlayer) {
                            continue;
                        }
                        for (const Server_Card *candidate : serverrules::permanentsOf(candidatePlayer)) {
                            if (declared.contains({activePlayer, candidate->getId()}) ||
                                (ctx.attackersConfirmed &&
                                 !ctx.unmetAtConfirm.contains({activePlayer, candidate->getId()})) ||
                                !matches(ctx, restriction.attacker, candidate, source, activePlayer, controllerId,
                                         holder.effect)) {
                                continue;
                            }
                            const rules::Match able =
                                ableToAttack(game, library, candidate, activePlayer, requiredAttacks);
                            if (able == rules::Match::No) {
                                continue;
                            }
                            ctx.add(activePlayer, candidate->getId(),
                                    able == rules::Match::Unknown
                                        ? QStringLiteral("%1 must attack if able because of %2; check by hand "
                                                         "whether it can attack")
                                              .arg(nameOf(candidate), nameOf(source))
                                        : QStringLiteral("%1 must attack if able because of %2")
                                              .arg(nameOf(candidate), nameOf(source)));
                        }
                    }
                }
            }
        }
    }

    // RING-TEMPTS: the Ring's level 1 evasion, read from the Ring emblem in the command zone (not a battlefield
    // permanent): a Ring-bearer can't be blocked by creatures with greater power.
    for (const CombatAttack &attack : ctx.requirementsOnly ? QList<CombatAttack>() : attacks) {
        const Server_Card *attacker = tableCard(game, attack.attackerPlayerId, attack.attackerCardId);
        if (!attacker || !attacker->isRingBearer() || !attacker->getZone()) {
            continue;
        }
        auto *controller = qobject_cast<Server_Player *>(attacker->getZone()->getPlayer());
        if (!controller || serverrules::ringLevelOf(controller) < 1) {
            continue;
        }
        const rules::CardFacts attackerFacts = serverrules::factsOf(library, attacker, true, false);
        if (!attackerFacts.powerKnown) {
            ctx.unsure = true;
            continue;
        }
        for (const auto &[blockerPlayerId, blockerCardId] : attack.blockers) {
            const Server_Card *blocker = tableCard(game, blockerPlayerId, blockerCardId);
            if (!blocker) {
                continue;
            }
            const rules::CardFacts blockerFacts = serverrules::factsOf(library, blocker, false, false);
            if (!blockerFacts.powerKnown) {
                ctx.unsure = true;
                continue;
            }
            if (blockerFacts.power > attackerFacts.power) {
                ctx.banBlock(blockerPlayerId, blockerCardId,
                             QStringLiteral("%1 can't block %2: the Ring-bearer can't be blocked by creatures with "
                                            "greater power")
                                 .arg(nameOf(blocker), nameOf(attacker)));
            }
        }
    }

    if (ctx.judge) {
        return ctx.issues;
    }

    // API-SMALL-1: Goad (CR 701.15). A goaded creature attacks each combat if able and attacks a player other than the
    // goader if able. Advisory like the statics above. One list of (creature, goader) pairs comes from the goad buffs
    // (lapse when the goader's next turn begins) and from the live `Goad$ True` statics (GOAD-STATIC); the checks below
    // read only that list.
    for (auto it = goadersByCard.cbegin(); it != goadersByCard.cend(); ++it) {
        const Server_Card *goaded = tableCard(game, activePlayer, it.key());
        if (!goaded || goaded->getFaceDown()) {
            continue;
        }
        const QList<int> &goaders = it.value();
        const CombatAttack *attack = nullptr;
        for (const CombatAttack &candidate : attacks) {
            if (candidate.attackerPlayerId == activePlayer && candidate.attackerCardId == goaded->getId()) {
                attack = &candidate;
                break;
            }
        }
        if (!attack) {
            if (ctx.attackersConfirmed && !ctx.unmetAtConfirm.contains({activePlayer, goaded->getId()})) {
                continue;
            }
            const rules::Match able = ableToAttack(game, library, goaded, activePlayer, requiredAttacks);
            if (able != rules::Match::No) {
                ctx.add(activePlayer, goaded->getId(),
                        able == rules::Match::Unknown
                            ? QStringLiteral("%1 is goaded and must attack if able; check by hand whether it can "
                                             "attack")
                                  .arg(nameOf(goaded))
                            : QStringLiteral("%1 is goaded and must attack if able").arg(nameOf(goaded)));
            }
            continue;
        }
        if (!goaders.contains(attack->defenderPlayerId)) {
            continue;
        }
        // Attacking one of several goaders is fine when every other opponent also goaded it (there is no
        // non-goader to attack), and when no non-goader opponent can be attacked.
        bool otherAble = false;
        bool otherUnknown = false;
        for (const Server_Player *other : serverrules::livePlayers(game)) {
            const int otherId = other->getPlayerId();
            if (otherId == activePlayer || goaders.contains(otherId)) {
                continue;
            }
            const rules::Match able = ableToAttack(game, library, goaded, activePlayer, requiredAttacks, otherId);
            otherAble = otherAble || able == rules::Match::Yes;
            otherUnknown = otherUnknown || able == rules::Match::Unknown;
            if (otherAble) {
                break;
            }
        }
        if (otherAble || otherUnknown) {
            ctx.add(activePlayer, goaded->getId(),
                    otherUnknown && !otherAble
                        ? QStringLiteral("%1 is goaded and must attack a player other than its goader if able; "
                                         "check by hand whether it can attack another player")
                              .arg(nameOf(goaded))
                        : QStringLiteral("%1 is goaded and must attack a player other than its goader if able")
                              .arg(nameOf(goaded)));
        }
    }

    // Encore (CR 702.141): a token made for one opponent attacks that player this turn if able. Advisory like goad: the
    // creature's attack is reported when it goes at anyone else, or when it stays home and could attack the player.
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.mustAttackPlayerId < 0 || buff.targetPlayerId != activePlayer) {
            continue;
        }
        const Server_Card *token = tableCard(game, buff.targetPlayerId, buff.targetCardId);
        bool playerLeft = true;
        for (const Server_Player *live : serverrules::livePlayers(game)) {
            playerLeft = playerLeft && live->getPlayerId() != buff.mustAttackPlayerId;
        }
        if (!token || token->getFaceDown() || playerLeft) {
            continue; // a player who left has no one to attack
        }
        const CombatAttack *declared = nullptr;
        for (const CombatAttack &candidate : attacks) {
            if (candidate.attackerPlayerId == buff.targetPlayerId && candidate.attackerCardId == buff.targetCardId) {
                declared = &candidate;
                break;
            }
        }
        // Only an attack on the player satisfies it (not a planeswalker or battle they control), and only a creature
        // that could attack the player (CR 508.1d, no cost paid) is held to it, staying home or going elsewhere.
        const bool satisfied =
            declared && declared->defenderPlayerId == buff.mustAttackPlayerId && declared->defenderCardId < 0;
        if (satisfied || (!declared && token->getTapped()) ||
            (!declared && ctx.attackersConfirmed &&
             !ctx.unmetAtConfirm.contains({buff.targetPlayerId, buff.targetCardId}))) {
            continue;
        }
        const rules::Match able = ableToAttackPlayer(game, library, token, buff.mustAttackPlayerId, requiredAttacks);
        if (able != rules::Match::No) {
            ctx.add(buff.targetPlayerId, buff.targetCardId,
                    able == rules::Match::Unknown
                        ? QStringLiteral("%1 must attack a specific player this turn if able; check by hand whether "
                                         "it can attack")
                              .arg(nameOf(token))
                        : QStringLiteral("%1 must attack a specific player this turn if able").arg(nameOf(token)));
        }
    }

    if (ctx.requirementsOnly) {
        if (ctx.total > ctx.issues.size()) {
            ctx.issues.append(
                {-1, -1, QStringLiteral("%1 more combat restrictions not shown").arg(ctx.total - ctx.issues.size())});
        }
        return ctx.issues;
    }

    // API-SMALL-4: Detain (CR 701.35). A detained permanent can't attack or block until the detainer's next turn.
    // Advisory like the statics above; the detain is an EndOfTurnBuff::detainedBy that lapses when that turn begins.
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.detainedBy < 0) {
            continue;
        }
        const Server_Card *detained = tableCard(game, buff.targetPlayerId, buff.targetCardId);
        if (!detained) {
            continue;
        }
        for (const CombatAttack &attack : attacks) {
            if (attack.attackerPlayerId == buff.targetPlayerId && attack.attackerCardId == buff.targetCardId) {
                ctx.add(buff.targetPlayerId, buff.targetCardId,
                        QStringLiteral("%1 can't attack because it is detained").arg(nameOf(detained)));
            }
            if (attack.blockers.contains({buff.targetPlayerId, buff.targetCardId})) {
                ctx.add(buff.targetPlayerId, buff.targetCardId,
                        QStringLiteral("%1 can't block because it is detained").arg(nameOf(detained)));
            }
        }
    }

    // PUMP-CANT-ATTACK: `HIDDEN CARDNAME can't attack or block.` gives the creature the `can't attack` keyword; an
    // attack by it is advisory, like Detain.
    for (const CombatAttack &attack : attacks) {
        const Server_Card *attacker = tableCard(game, attack.attackerPlayerId, attack.attackerCardId);
        if (attacker && combatKeywordsOf(library, attacker).contains(QString::fromLatin1(rules::kPumpCantAttack))) {
            ctx.add(attack.attackerPlayerId, attack.attackerCardId,
                    QStringLiteral("%1 can't attack").arg(nameOf(attacker)));
        }
    }

    // COMBAT-REQS: MustBlock ("target creature blocks this creature this turn if able"). Advisory like goad: once
    // blocks are being declared, an untapped creature with an EndOfTurnBuff::mustBlockAttacker* that doesn't block
    // that attacker, while the attacker attacks the creature's controller and could be blocked by it (flying needs
    // flying or reach), is reported. Other evasion and blocking costs are left to the players.
    if (blockersDeclared || game->getActivePhase() == combat::DECLARE_BLOCKERS_PHASE) {
        QSet<QPair<int, int>> eotBlocking;
        for (const CombatAttack &a : attacks) {
            for (const auto &b : a.blockers) {
                eotBlocking.insert(b);
            }
        }
        for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
            if (buff.mustBlockAttackerCardId < 0) {
                continue;
            }
            const Server_Card *blocker = tableCard(game, buff.targetPlayerId, buff.targetCardId);
            if (!blocker ||
                (blocker->getTapped() && !combatBlocksAsThoughUntapped(game, library, blocker, buff.targetPlayerId)) ||
                blocker->getFaceDown()) {
                continue;
            }
            for (const CombatAttack &attack : attacks) {
                if (attack.attackerPlayerId != buff.mustBlockAttackerPlayerId ||
                    attack.attackerCardId != buff.mustBlockAttackerCardId ||
                    attack.defenderPlayerId != buff.targetPlayerId ||
                    attack.blockers.contains({buff.targetPlayerId, blocker->getId()})) {
                    continue;
                }
                const Server_Card *attacker = tableCard(game, attack.attackerPlayerId, attack.attackerCardId);
                if (!attacker || !canBeMadeToBlock(game, library, attack, attacker, blocker) ||
                    !hasPlace(attack, attacker, buff.targetPlayerId, blocker->getId()) ||
                    !menaceHasPartner(game, library, attack, attacker, blocker, buff.targetPlayerId, eotBlocking)) {
                    continue;
                }
                ctx.add(buff.targetPlayerId, blocker->getId(),
                        QStringLiteral("%1 must block %2 if able").arg(nameOf(blocker), nameOf(attacker)));
            }
        }
    }

    // PUMP-MUST-BE-BLOCKED: an attacker a Pump (or a static: Lure) gave `must be blocked if able` or `all creatures
    // able to block it do so` (EndOfTurnBuff keywords). Advisory like the requirements above. One able blocker
    // satisfies the first; the second flags each able creature that isn't blocking it. A creature blocking another
    // attacker that has either requirement is excused.
    for (const auto &run : deferredCounts) {
        run();
    }
    if (blockersDeclared || game->getActivePhase() == combat::DECLARE_BLOCKERS_PHASE) {
        QSet<QPair<int, int>> blocking;
        QSet<QPair<int, int>> required;
        QSet<QPair<int, int>> wantsAll;
        QHash<QPair<int, int>, QList<rules::ValidSelector>> mustBeBlockedBy;
        for (const CombatAttack &a : attacks) {
            for (const auto &b : a.blockers) {
                blocking.insert(b);
            }
            const Server_Card *attacker = tableCard(game, a.attackerPlayerId, a.attackerCardId);
            if (!attacker) {
                continue;
            }
            const QStringList keywords = combatKeywordsOf(library, attacker);
            const QPair<int, int> key{a.attackerPlayerId, a.attackerCardId};
            if (keywords.contains(QString::fromLatin1(rules::kPumpMustBeBlocked)) ||
                staticMustBeBlocked.contains(key)) {
                required.insert(key);
            }
            if (keywords.contains(QString::fromLatin1(rules::kPumpAllMustBlock)) || staticAllMustBlock.contains(key)) {
                required.insert(key);
                wantsAll.insert(key);
            }
            // `MustBeBlockedBy <valid>` (printed or granted): at least one able creature it selects must block it.
            for (const QString &keyword : keywords) {
                if (!keyword.startsWith(QLatin1String("MustBeBlockedBy ")) &&
                    !keyword.startsWith(QLatin1String("MustBeBlockedBy:"))) {
                    continue;
                }
                const rules::ValidSelector selector = rules::ValidSelector::parse(keyword.mid(16).trimmed());
                if (selector.isSupported()) {
                    mustBeBlockedBy[key].append(selector);
                }
            }
        }
        for (const CombatAttack &attack : attacks) {
            const QPair<int, int> key{attack.attackerPlayerId, attack.attackerCardId};
            const Server_Card *attacker = required.contains(key) ? tableCard(game, key.first, key.second) : nullptr;
            auto *defender =
                attacker ? qobject_cast<Server_Player *>(game->getPlayers().value(attack.defenderPlayerId, nullptr))
                         : nullptr;
            if (!defender) {
                continue;
            }
            bool anyAble = false;
            for (const Server_Card *blocker : serverrules::permanentsOf(defender)) {
                bool excused = false;
                for (const CombatAttack &other : attacks) {
                    excused =
                        excused || (&other != &attack &&
                                    (required.contains({other.attackerPlayerId, other.attackerCardId}) ||
                                     mustBeBlockedBy.contains({other.attackerPlayerId, other.attackerCardId}) ||
                                     filteredAllMustBlock.contains({other.attackerPlayerId, other.attackerCardId})) &&
                                    other.blockers.contains({attack.defenderPlayerId, blocker->getId()}));
                }
                if (excused || !hasPlace(attack, attacker, attack.defenderPlayerId, blocker->getId()) ||
                    !ableToBlock(game, library, attack, attacker, blocker, attack.defenderPlayerId, blocking)) {
                    continue;
                }
                anyAble = true;
                if (wantsAll.contains(key) && !attack.blockers.contains({attack.defenderPlayerId, blocker->getId()})) {
                    ctx.add(attack.defenderPlayerId, blocker->getId(),
                            QStringLiteral("%1 must block %2 if able (all creatures able to block it do so)")
                                .arg(nameOf(blocker), nameOf(attacker)));
                }
            }
            if (anyAble && attack.blockers.isEmpty() && !wantsAll.contains(key)) {
                ctx.add(attack.attackerPlayerId, attack.attackerCardId,
                        QStringLiteral("%1 must be blocked if able").arg(nameOf(attacker)));
            }
        }
        // `MustBeBlockedBy <valid>`: if a creature the selector picks is able to block the attacker, one of them does.
        for (const CombatAttack &attack : attacks) {
            const QPair<int, int> key{attack.attackerPlayerId, attack.attackerCardId};
            const auto selectors = mustBeBlockedBy.constFind(key);
            const Server_Card *attacker =
                selectors != mustBeBlockedBy.constEnd() ? tableCard(game, key.first, key.second) : nullptr;
            auto *defender =
                attacker ? qobject_cast<Server_Player *>(game->getPlayers().value(attack.defenderPlayerId, nullptr))
                         : nullptr;
            if (!defender) {
                continue;
            }
            // CR 509.1c: each `MustBeBlockedBy` requirement is obeyed independently, if able.
            bool violated = false;
            for (const rules::ValidSelector &selector : *selectors) {
                bool anyAble = false;
                bool satisfied = false;
                for (const Server_Card *blocker : serverrules::permanentsOf(defender)) {
                    if (!matches(ctx, selector, blocker, attacker, attack.defenderPlayerId, attack.attackerPlayerId)) {
                        continue;
                    }
                    if (attack.blockers.contains({attack.defenderPlayerId, blocker->getId()})) {
                        satisfied = true;
                        break;
                    }
                    // A creature blocking another attacker with a blocking requirement is excused.
                    bool excused = false;
                    for (const CombatAttack &other : attacks) {
                        excused = excused ||
                                  (&other != &attack &&
                                   (required.contains({other.attackerPlayerId, other.attackerCardId}) ||
                                    mustBeBlockedBy.contains({other.attackerPlayerId, other.attackerCardId}) ||
                                    filteredAllMustBlock.contains({other.attackerPlayerId, other.attackerCardId})) &&
                                   other.blockers.contains({attack.defenderPlayerId, blocker->getId()}));
                    }
                    anyAble =
                        anyAble ||
                        (!excused && hasPlace(attack, attacker, attack.defenderPlayerId, blocker->getId()) &&
                         ableToBlock(game, library, attack, attacker, blocker, attack.defenderPlayerId, blocking));
                }
                violated = violated || (anyAble && !satisfied);
            }
            if (violated) {
                ctx.add(attack.attackerPlayerId, attack.attackerCardId,
                        QStringLiteral("%1 must be blocked by a creature it names if able").arg(nameOf(attacker)));
            }
        }
        // `MustBeBlockedByAll:<valid>`: each creature that matches the filter and is able to block the attacker does.
        for (const CombatAttack &attack : attacks) {
            const QPair<int, int> key{attack.attackerPlayerId, attack.attackerCardId};
            const auto filters = filteredAllMustBlock.constFind(key);
            const Server_Card *attacker = filters != filteredAllMustBlock.constEnd() && !wantsAll.contains(key)
                                              ? tableCard(game, key.first, key.second)
                                              : nullptr;
            auto *defender =
                attacker ? qobject_cast<Server_Player *>(game->getPlayers().value(attack.defenderPlayerId, nullptr))
                         : nullptr;
            if (!defender) {
                continue;
            }
            for (const Server_Card *blocker : serverrules::permanentsOf(defender)) {
                // CR 509.1c: a creature already blocking another attacker with a blocking requirement is excused.
                bool excused = false;
                for (const CombatAttack &other : attacks) {
                    const QPair<int, int> otherKey{other.attackerPlayerId, other.attackerCardId};
                    excused = excused || (&other != &attack &&
                                          (required.contains(otherKey) || filteredAllMustBlock.contains(otherKey) ||
                                           mustBeBlockedBy.contains(otherKey)) &&
                                          other.blockers.contains({attack.defenderPlayerId, blocker->getId()}));
                }
                if (excused) {
                    continue;
                }
                bool selected = false;
                for (const BlockFilter &filter : *filters) {
                    selected = selected || matches(ctx, filter.selector, blocker, filter.source,
                                                   attack.defenderPlayerId, filter.controllerId, filter.effect);
                }
                if (!selected || attack.blockers.contains({attack.defenderPlayerId, blocker->getId()}) ||
                    !hasPlace(attack, attacker, attack.defenderPlayerId, blocker->getId()) ||
                    !ableToBlock(game, library, attack, attacker, blocker, attack.defenderPlayerId, blocking)) {
                    continue;
                }
                ctx.add(attack.defenderPlayerId, blocker->getId(),
                        QStringLiteral("%1 must block %2 if able (every such creature able to block it does)")
                            .arg(nameOf(blocker), nameOf(attacker)));
            }
        }
    }

    if (ctx.total > ctx.issues.size()) {
        ctx.issues.append(
            {-1, -1, QStringLiteral("%1 more combat restrictions not shown").arg(ctx.total - ctx.issues.size())});
    }
    return ctx.issues;
}

QList<CombatIssue> combatRestrictionIssues(Server_Game *game,
                                           const rules::CardScriptLibrary &library,
                                           const QList<CombatAttack> &attacks,
                                           bool blockersDeclared)
{
    const serverrules::BoardEvalScope evalScope(game, library);
    Context ctx{game, library, {}, 0};
    return restrictionPass(ctx, attacks, blockersDeclared);
}

QList<CombatIssue>
attackRequirementIssues(Server_Game *game, const rules::CardScriptLibrary &library, const QList<CombatAttack> &attacks)
{
    const serverrules::BoardEvalScope evalScope(game, library);
    Context ctx{game, library, {}, 0};
    ctx.requirementsOnly = true;
    return restrictionPass(ctx, attacks, false);
}

QHash<const Server_Card *, AttackRequirementMarker> attackRequirementMarkers(Server_Game *game,
                                                                             const rules::CardScriptLibrary &library)
{
    QHash<const Server_Card *, AttackRequirementMarker> markers;
    if (!game || !game->getAutomateCardEffects()) {
        return markers;
    }
    const serverrules::BoardEvalScope evalScope(game, library);
    const QList<Server_Player *> livePlayers = serverrules::livePlayers(game);
    QHash<int, Server_CardZone *> tableByPlayer;
    for (Server_Player *player : livePlayers) {
        tableByPlayer.insert(player->getPlayerId(), player->getZones().value(ZoneNames::TABLE));
    }
    Context ctx{game, library, {}, 0};
    auto addGoad = [&](const Server_Card *card, int goaderId) {
        if (!card || card->getFaceDown() || !serverrules::exists(card)) {
            return;
        }
        AttackRequirementMarker &marker = markers[card];
        const QString name = playerName(game, goaderId);
        if (!marker.goadedBy.contains(name)) {
            marker.goadedBy.append(name);
        }
        marker.mustAttack = true;
    };
    // Goad buffs and MustAttackPlayer$ buffs, read directly without walking every static per player.
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.goadedBy >= 0) {
            Server_CardZone *table = tableByPlayer.value(buff.targetPlayerId, nullptr);
            addGoad(table ? table->getCard(buff.targetCardId) : nullptr, buff.goadedBy);
        }
        if (buff.mustAttackPlayerId >= 0) {
            Server_CardZone *table = tableByPlayer.value(buff.targetPlayerId, nullptr);
            const Server_Card *card = table ? table->getCard(buff.targetCardId) : nullptr;
            if (card && !card->getFaceDown() && serverrules::exists(card)) {
                markers[card].mustAttack = true;
            }
        }
    }
    if (!mayHaveAttackRequirementStatics(game, library, livePlayers)) {
        return markers;
    }
    // MustAttack statics, read from the same holders and selectors as the combat restriction pass.
    QList<serverrules::EffectStaticSource> effectSources;
    const QList<Holder> holders = combatHolders(game, library, livePlayers, effectSources);
    bool anyGoadStatic = false;
    for (const Holder &holder : holders) {
        for (const rules::ScriptAbility &ability : holder.statics) {
            anyGoadStatic = anyGoadStatic || ability.has(QStringLiteral("Goad"));
        }
    }
    if (anyGoadStatic) {
        // Goad statics are rare; walk them through the shared Goad reader (which also re-adds identical buffs).
        for (Server_Player *player : livePlayers) {
            Server_CardZone *table = tableByPlayer.value(player->getPlayerId(), nullptr);
            if (!table) {
                continue;
            }
            for (const auto &[cardId, goaderId] : goadedCreatures(ctx, player->getPlayerId())) {
                addGoad(table->getCard(cardId), goaderId);
            }
        }
    }
    std::optional<bool> typesMutable;
    for (const Holder &holder : holders) {
        Server_Player *controller = holder.controller;
        const Server_Card *source = holder.source;
        const int controllerId = controller->getPlayerId();
        for (const rules::ScriptAbility &ability : holder.statics) {
            const rules::CardFace *costFace = holder.fromEffect ? nullptr : holder.face;
            const rules::CombatRestriction restriction = costFace
                                                             ? rules::CombatRestriction::parse(ability, costFace->svars)
                                                             : rules::CombatRestriction::parse(ability);
            if (restriction.kind != rules::CombatRestriction::MustAttack || !restriction.isSupported() ||
                !extraGatesHold(ctx, restriction, controller)) {
                continue;
            }
            if (restriction.condition.conditional) {
                const rules::CardFace *sourceFace = holder.face ? holder.face : serverrules::faceOf(library, source);
                if (!typesMutable) {
                    typesMutable = serverrules::anyTypeChangingStatic(livePlayers, library);
                }
                const rules::BoardView board =
                    serverrules::buildBoard(livePlayers, library, controller, source, *typesMutable);
                if (restriction.condition.evaluate(restriction.condition.measure(
                        board, sourceFace ? sourceFace->svars : QMap<QString, QString>())) != rules::Match::Yes) {
                    continue;
                }
            }
            for (Server_Player *candidatePlayer : livePlayers) {
                const int candidatePlayerId = candidatePlayer->getPlayerId();
                Server_CardZone *table = candidatePlayer->getZones().value(ZoneNames::TABLE);
                if (!table) {
                    continue;
                }
                for (const Server_Card *candidate : table->getCards()) {
                    if (candidate->getFaceDown() || !serverrules::exists(candidate)) {
                        continue;
                    }
                    if (!matches(ctx, restriction.attacker, candidate, source, candidatePlayerId, controllerId,
                                 holder.effect) ||
                        !passesCardTests(ctx, restriction.cardTests, candidate, controllerId)) {
                        continue;
                    }
                    markers[candidate].mustAttack = true;
                }
            }
        }
    }
    return markers;
}

/// blockVerdict; @p needsPayment (when given) tells whether the block is allowed only if a cost is paid.
static BlockVerdict judgeBlock(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const CombatAttack &attack,
                               const Server_Card *attacker,
                               const Server_Card *blocker,
                               bool *needsPayment)
{
    if (!game->getAutomateCardEffects() || !attacker || !blocker) {
        return {BlockVerdict::Unknown, {}};
    }
    const serverrules::BoardEvalScope evalScope(game, library);
    const QString evasion = evasionReason(game, library, attacker, blocker);
    if (!evasion.isEmpty()) {
        return {BlockVerdict::Illegal, evasion};
    }
    const Server_CardZone *zone = blocker->getZone();
    const Server_Player *owner = zone ? qobject_cast<const Server_Player *>(zone->getPlayer()) : nullptr;
    if (!owner) {
        return {BlockVerdict::Unknown, {}};
    }
    Context ctx{game, library, {}, 0};
    ctx.judge = true;
    ctx.judgePlayer = owner->getPlayerId();
    ctx.judgeCard = blocker->getId();
    CombatAttack single = attack;
    single.blockers = {{ctx.judgePlayer, ctx.judgeCard}};
    restrictionPass(ctx, {single}, false);
    if (needsPayment) {
        *needsPayment = ctx.needsPayment;
    }
    if (ctx.certainNo) {
        return {BlockVerdict::Illegal, ctx.noReason};
    }
    return {ctx.unsure ? BlockVerdict::Unknown : BlockVerdict::Legal, {}};
}

BlockVerdict blockVerdict(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const CombatAttack &attack,
                          const Server_Card *attacker,
                          const Server_Card *blocker)
{
    return judgeBlock(game, library, attack, attacker, blocker, nullptr);
}

namespace
{

bool canBeMadeToBlock(Server_Game *game,
                      const rules::CardScriptLibrary &library,
                      const CombatAttack &attack,
                      const Server_Card *attacker,
                      const Server_Card *blocker)
{
    const serverrules::BoardEvalScope evalScope(game, library);
    if (!blocker || blocker->isSuspected() ||
        combatKeywordsOf(library, blocker).contains(QString::fromLatin1(rules::kPumpCantBlock))) {
        return false;
    }
    const Server_CardZone *zone = blocker->getZone();
    const int playerId = zone && zone->getPlayer() ? zone->getPlayer()->getPlayerId() : -1;
    for (const EndOfTurnBuff &buff : game->getEotBuffs()) {
        if (buff.detainedBy >= 0 && buff.targetPlayerId == playerId && buff.targetCardId == blocker->getId()) {
            return false;
        }
    }
    bool needsPayment = false;
    const BlockVerdict verdict = judgeBlock(game, library, attack, attacker, blocker, &needsPayment);
    return verdict.kind != BlockVerdict::Illegal && !needsPayment;
}

/// Whether a static of @p kind (condition holding, `attacker` matching @p card of @p cardPlayerId) is in force.
bool staticAppliesTo(Server_Game *game,
                     const rules::CardScriptLibrary &library,
                     rules::CombatRestriction::Kind kind,
                     const Server_Card *card,
                     int cardPlayerId,
                     bool *optionalOut = nullptr,
                     const Server_Card *other = nullptr,
                     int otherPlayerId = -1,
                     int defenderPlayerId = -1)
{
    if (!game->getAutomateCardEffects()) {
        return false;
    }
    const serverrules::BoardEvalScope evalScope(game, library);
    // A mandatory static wins; an `Optional$ True` one counts only when the caller asks for it (optionalOut).
    bool found = false;
    if (optionalOut) {
        *optionalOut = false;
    }
    auto take = [&](const rules::CombatRestriction &restriction) {
        if (restriction.optional) {
            if (!optionalOut) {
                return false;
            }
            *optionalOut = true;
            found = true;
            return false; // keep looking for a mandatory one
        }
        if (optionalOut) {
            *optionalOut = false;
        }
        return true;
    };
    Context ctx{game, library, {}, 0};
    const QList<Server_Player *> livePlayers = serverrules::livePlayers(game);
    std::optional<bool> typesMutable;
    // What a kind reads beside the subject card: the blocker of a reach grant, the attacked player of a haste or
    // defender grant.
    const auto extraHolds = [&](const rules::CombatRestriction &restriction, const Server_Card *source,
                                int controllerId, const serverrules::EffectStaticSource *effect) {
        if (restriction.kind == rules::CombatRestriction::ReachBlock) {
            return other && matches(ctx, restriction.blocker, other, source, otherPlayerId, controllerId, effect);
        }
        if (restriction.kind == rules::CombatRestriction::HasteAttack && restriction.hasteOpponentsOnly) {
            return defenderPlayerId >= 0 && defenderPlayerId != controllerId;
        }
        if (restriction.kind == rules::CombatRestriction::IgnoreDefender && restriction.defenderAttackedYouLastTurn) {
            const auto history = game->getTurnHistory();
            return defenderPlayerId >= 0 && history && history->attackedYouLastTurn(defenderPlayerId, controllerId);
        }
        return true;
    };
    // Granted by an Effect.
    for (const serverrules::EffectStaticSource &effect : serverrules::effectStaticSources(game, library)) {
        const rules::CombatRestriction restriction = rules::CombatRestriction::parse(effect.ability);
        if (restriction.kind == kind && restriction.isSupported() && !restriction.condition.conditional &&
            matches(ctx, restriction.attacker, card, effect.card, cardPlayerId, effect.controller->getPlayerId(),
                    &effect) &&
            extraHolds(restriction, effect.card, effect.controller->getPlayerId(), &effect) &&
            passesCardTests(ctx, restriction.cardTests, card, effect.controller->getPlayerId()) && take(restriction)) {
            return true;
        }
    }
    const StaticGrants grantedStatics(game, library, false, true);
    for (Server_Player *controller : livePlayers) {
        for (const Server_Card *source : serverrules::permanentsOf(controller)) {
            const rules::CardFace *printed = source->getFaceDown() ? nullptr : serverrules::faceOf(library, source);
            if (!printed) {
                continue;
            }
            // AG2: the printed lines, then those granted to this permanent (with their grantor's SVars).
            struct Line
            {
                const rules::ScriptAbility *ability;
                const rules::CardFace *face;
            };
            QList<Line> lines;
            for (const rules::ScriptAbility &ability : printed->statics) {
                lines.append({&ability, printed});
            }
            QList<GrantedStatic> granted;
            if (!grantedStatics.empty()) {
                granted = grantedStatics.of(source);
                for (const GrantedStatic &g : granted) {
                    if (!g.uncertain) {
                        lines.append({&g.ability, g.face});
                    }
                }
            }
            for (const Line &entry : lines) {
                const rules::ScriptAbility &ability = *entry.ability;
                const rules::CardFace *face = entry.face;
                const rules::CombatRestriction restriction = rules::CombatRestriction::parse(ability);
                if (restriction.kind != kind || !restriction.isSupported() ||
                    !restriction.condition.unmeasurable(face->svars).isEmpty()) {
                    continue;
                }
                if (restriction.condition.conditional) {
                    if (!typesMutable) {
                        typesMutable = serverrules::anyTypeChangingStatic(livePlayers, library);
                    }
                    const rules::BoardView board =
                        serverrules::buildBoard(livePlayers, library, controller, source, *typesMutable);
                    if (restriction.condition.evaluate(restriction.condition.measure(board, face->svars)) !=
                        rules::Match::Yes) {
                        continue;
                    }
                }
                if (matches(ctx, restriction.attacker, card, source, cardPlayerId, controller->getPlayerId()) &&
                    extraHolds(restriction, source, controller->getPlayerId(), nullptr) &&
                    passesCardTests(ctx, restriction.cardTests, card, controller->getPlayerId()) && take(restriction)) {
                    return true;
                }
            }
        }
    }
    return found;
}

} // namespace

bool combatIgnoresDefender(Server_Game *game,
                           const rules::CardScriptLibrary &library,
                           const Server_Card *attacker,
                           int attackerPlayerId,
                           int defenderPlayerId)
{
    return staticAppliesTo(game, library, rules::CombatRestriction::IgnoreDefender, attacker, attackerPlayerId, nullptr,
                           nullptr, -1, defenderPlayerId);
}

bool combatAttacksAsThoughHaste(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const Server_Card *attacker,
                                int attackerPlayerId,
                                int defenderPlayerId,
                                int defenderCardId)
{
    const serverrules::BoardEvalScope evalScope(game, library);
    if (defenderCardId >= 0) {
        // ValidTarget$ Opponent,Planeswalker.OppCtrl names no battle (CR 310): among permanents only a planeswalker
        // passes. A static with no target filter reads no defender.
        const auto *defender = qobject_cast<Server_Player *>(game->getPlayers().value(defenderPlayerId, nullptr));
        Server_CardZone *table = defender ? defender->getZones().value(ZoneNames::TABLE) : nullptr;
        const Server_Card *target = table ? table->getCard(defenderCardId) : nullptr;
        if (!target ||
            !serverrules::factsOf(library, target, true, true).types.contains(QStringLiteral("Planeswalker"))) {
            defenderPlayerId = -1;
        }
    }
    return staticAppliesTo(game, library, rules::CombatRestriction::HasteAttack, attacker, attackerPlayerId, nullptr,
                           nullptr, -1, defenderPlayerId);
}

bool combatBlocksAsThoughUntapped(Server_Game *game,
                                  const rules::CardScriptLibrary &library,
                                  const Server_Card *blocker,
                                  int blockerPlayerId)
{
    return staticAppliesTo(game, library, rules::CombatRestriction::BlockTapped, blocker, blockerPlayerId);
}

bool combatBlocksAsThoughReach(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const Server_Card *attacker,
                               int attackerPlayerId,
                               const Server_Card *blocker,
                               int blockerPlayerId)
{
    return staticAppliesTo(game, library, rules::CombatRestriction::ReachBlock, attacker, attackerPlayerId, nullptr,
                           blocker, blockerPlayerId);
}

bool combatAssignsToughness(Server_Game *game,
                            const rules::CardScriptLibrary &library,
                            const Server_Card *card,
                            int playerId)
{
    return staticAppliesTo(game, library, rules::CombatRestriction::ToughnessDamage, card, playerId);
}

bool combatAssignsNegativePowerAsPositive(Server_Game *game,
                                          const rules::CardScriptLibrary &library,
                                          const Server_Card *card,
                                          int playerId)
{
    return staticAppliesTo(game, library, rules::CombatRestriction::NegativePowerDamage, card, playerId);
}

bool combatAssignsNone(Server_Game *game,
                       const rules::CardScriptLibrary &library,
                       const Server_Card *card,
                       int playerId)
{
    return staticAppliesTo(game, library, rules::CombatRestriction::NoCombatDamage, card, playerId);
}

bool combatAssignsAsUnblocked(Server_Game *game,
                              const rules::CardScriptLibrary &library,
                              const Server_Card *card,
                              int playerId,
                              bool *optionalOut)
{
    return staticAppliesTo(game, library, rules::CombatRestriction::AssignUnblocked, card, playerId, optionalOut);
}
