// ChangeZoneAll and SacrificeAll: the support side. The resolve side is game/effects/zone_all_handler.cpp in the
// network library.

#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../target_spec.h"
#include "../valid_selector.h"
#include "../zone_move_spec.h"

namespace rules
{

namespace
{

/// VALID-SELECTOR-EXT: `cmcLEX` style tests read SVar X; the resolver evaluates it, so they are supported when the
/// script's X is an expression the server can compute.
bool selectorXReadable(const QMap<QString, QString> *svars)
{
    return svars && svars->contains(QStringLiteral("X")) &&
           CountExpr::parseAmount(QStringLiteral("X"), *svars).isSupported();
}

/// The links after a shuffle are planned against the library as it was before it, so only links that read no
/// library card may follow.
bool shuffleChainSafe(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    static const QSet<QString> safe = {"Draw", "GainLife", "LoseLife", "Fog", "Cleanup", "ChangeZoneAll"};
    QString next = ability.param(QStringLiteral("SubAbility")).trimmed();
    for (int depth = 0; !next.isEmpty(); ++depth) {
        if (!svars || !svars->contains(next) || depth >= 8) {
            return false;
        }
        const ScriptAbility link = ScriptAbility::parse(svars->value(next));
        if (!safe.contains(link.api)) {
            return false;
        }
        next = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    return true;
}

/// ChangeZoneAll from the battlefield, one graveyard or exile to the battlefield, a graveyard, exile, hand or
/// library, chosen by ChangeType$ at resolve. A library is entered shuffled (Shuffle$ True) or on
/// the bottom in a random order (LibraryPosition$ -1 with RandomOrder$ True). A hand origin is the same, and
/// `Origin$ Hand,Graveyard | UseAllOriginZones$ True` shuffles both into the library. Library origins, ordered
/// library destinations, Defined$ and ChangeNum$ keep the link manual.
/// STAPLES-1: `ValidTgts$ Player` / `Opponent` with a graveyard origin acts on the targeted player's graveyard only
/// (Bojuka Bog); with a battlefield origin it acts on the permanents that player controls (River's Rebuke). Card
/// targets, TargetMin$ / TargetMax$ and other origins keep the link manual.
QStringList checkChangeZoneAll(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"ChangeType",      "Origin",          "Destination",
                                          "GainControl",     "ValidTgts",       "Shuffle",
                                          "RememberChanged", "LibraryPosition", "RandomOrder",
                                          "UseAllOriginZones", "Tapped",         "Defined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    // Defined$ You / Opponent / Player: whose zone is acted on (the caster's, each opponent's, every player's).
    // TargetedPlayer / TargetedController / TriggeredPlayer / Remembered stay manual until script_support chain
    // visibility is wired.
    if (ability.has(QStringLiteral("Defined"))) {
        const QString who = ability.param(QStringLiteral("Defined")).trimmed();
        const bool namedPlayer =
            who == QLatin1String("You") || who == QLatin1String("Opponent") || who == QLatin1String("Player");
        if (!namedPlayer || ability.has(QStringLiteral("ValidTgts"))) {
            reasons.append(QStringLiteral("param:ChangeZoneAll.Defined"));
        } else {
            reasons.removeAll(QStringLiteral("defined:ChangeZoneAll.") + who);
        }
    }
    const ZoneMoveSpec spec = ZoneMoveSpec::parse(ability);
    // RememberChanged$ True: the cards the link moves are remembered for the later links of the resolve. Any other
    // value (or a leftover from another resolve) stays manual.
    if (ability.has(QStringLiteral("RememberChanged")) &&
        ability.param(QStringLiteral("RememberChanged")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:ChangeZoneAll.RememberChanged"));
    }
    for (const QString &reason : spec.unsupported) {
        // Parameters outside `allowed` were already reported as param:<api>.<key>.
        if (!reason.startsWith(QLatin1String("zone-param:"))) {
            reasons.append(reason);
        }
    }
    // Tapped$ True: the cards enter the battlefield tapped, from a graveyard, exile or hand.
    if (ability.has(QStringLiteral("Tapped")) &&
        (ability.param(QStringLiteral("Tapped")).trimmed() != QLatin1String("True") || !spec.hasDestination ||
         spec.destination != ZoneMoveSpec::Zone::Battlefield || spec.origins.size() != 1 ||
         spec.origins.first() == ZoneMoveSpec::Zone::Battlefield)) {
        reasons.append(QStringLiteral("param:ChangeZoneAll.Tapped"));
    }
    if (ability.has(QStringLiteral("GainControl"))) {
        const QString val = ability.param(QStringLiteral("GainControl")).trimmed();
        if ((val != QLatin1String("True") && val != QLatin1String("False")) ||
            (val == QLatin1String("True") &&
             (!spec.hasDestination || spec.destination != ZoneMoveSpec::Zone::Battlefield))) {
            reasons.append(QStringLiteral("param:ChangeZoneAll.GainControl"));
        }
    }
    if (!ability.has(QStringLiteral("ChangeType"))) {
        reasons.append(QStringLiteral("valid:ChangeZoneAll.nothing-valid"));
    } else {
        for (const QString &part : ValidSelector::parse(spec.changeType, selectorXReadable(svars)).unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    // UseAllOriginZones$ True: every listed origin zone is moved, not one chosen. Only the hand + graveyard shuffled into
    // the library ("each player shuffles their hand and graveyard into their library") is resolved.
    const bool useAll = ability.param(QStringLiteral("UseAllOriginZones")).trimmed() == QLatin1String("True");
    if (ability.has(QStringLiteral("UseAllOriginZones")) && !useAll) {
        reasons.append(QStringLiteral("param:ChangeZoneAll.UseAllOriginZones"));
    }
    const bool handAndGrave = spec.origins.size() == 2 && spec.origins.contains(ZoneMoveSpec::Zone::Hand) &&
                              spec.origins.contains(ZoneMoveSpec::Zone::Graveyard);
    const bool multiOrigin = useAll && handAndGrave && spec.hasDestination &&
                             spec.destination == ZoneMoveSpec::Zone::Library &&
                             ability.param(QStringLiteral("Shuffle")).trimmed() == QLatin1String("True");
    if (multiOrigin) {
        // checked below: Shuffle$ True into the library, no LibraryPosition / RandomOrder
    } else if (spec.origins.size() != 1 ||
               (spec.origins.first() != ZoneMoveSpec::Zone::Battlefield &&
                spec.origins.first() != ZoneMoveSpec::Zone::Graveyard &&
                spec.origins.first() != ZoneMoveSpec::Zone::Exile &&
                spec.origins.first() != ZoneMoveSpec::Zone::Hand)) {
        reasons.append(QStringLiteral("zone:ChangeZoneAll.Origin.") +
                       ability.param(QStringLiteral("Origin"), QStringLiteral("(none)")).trimmed());
    } else if (spec.hasDestination) {
        const ZoneMoveSpec::Zone to = spec.destination;
        const bool toBattlefield = to == ZoneMoveSpec::Zone::Battlefield;
        const bool bottomRandom = !ability.has(QStringLiteral("Shuffle")) &&
                                  ability.param(QStringLiteral("LibraryPosition")).trimmed() == QLatin1String("-1") &&
                                  ability.param(QStringLiteral("RandomOrder")).trimmed() == QLatin1String("True");
        const bool ok = to == ZoneMoveSpec::Zone::Graveyard || to == ZoneMoveSpec::Zone::Exile ||
                        to == ZoneMoveSpec::Zone::Hand || toBattlefield ||
                        (to == ZoneMoveSpec::Zone::Library && (ability.has(QStringLiteral("Shuffle")) || bottomRandom));
        const bool same = to == spec.origins.first();
        if (!ok || same) {
            reasons.append(QStringLiteral("zone:ChangeZoneAll.Destination.") +
                           ability.param(QStringLiteral("Destination"), QStringLiteral("(none)")).trimmed());
        }
    }
    if (ability.has(QStringLiteral("LibraryPosition")) || ability.has(QStringLiteral("RandomOrder"))) {
        const bool oneOrigin = spec.origins.size() == 1;
        if (!oneOrigin || !spec.hasDestination || spec.destination != ZoneMoveSpec::Zone::Library ||
            ability.has(QStringLiteral("Shuffle")) ||
            ability.param(QStringLiteral("LibraryPosition")).trimmed() != QLatin1String("-1") ||
            ability.param(QStringLiteral("RandomOrder")).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:ChangeZoneAll.LibraryPosition"));
        }
    }
    if (ability.has(QStringLiteral("Shuffle")) &&
        (ability.param(QStringLiteral("Shuffle")).trimmed() != QLatin1String("True") || !spec.hasDestination ||
         spec.destination != ZoneMoveSpec::Zone::Library || !shuffleChainSafe(ability, svars))) {
        reasons.append(QStringLiteral("param:ChangeZoneAll.Shuffle"));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec target = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        const bool playerOnly = target.players != TargetSpec::None && !target.hasCards && target.isSupported();
        // A battlefield origin acts on the permanents the targeted player controls.
        const bool fromTargetable =
            spec.origins.size() == 1 && (spec.origins.first() == ZoneMoveSpec::Zone::Graveyard ||
                                         spec.origins.first() == ZoneMoveSpec::Zone::Battlefield ||
                                         spec.origins.first() == ZoneMoveSpec::Zone::Hand);
        if (!playerOnly || !fromTargetable || ability.has(QStringLiteral("TargetMin")) ||
            ability.has(QStringLiteral("TargetMax"))) {
            reasons.append(QStringLiteral("targets:ChangeZoneAll"));
        }
    }
    return reasons;
}

/// SacrificeAll: every permanent matching ValidCards$, or the cards Defined$ names (Self, Enchanted, Equipped), goes
/// to its owner's graveyard. Controller$ You keeps only the caster's own permanents. Defined$ with ValidCards$, other
/// Defined$ / Controller$ forms and targets keep the link manual.
QStringList checkSacrificeAll(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidCards", "Defined", "Controller", "RememberSacrificed"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("RememberSacrificed")) &&
        ability.param(QStringLiteral("RememberSacrificed")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:SacrificeAll.RememberSacrificed"));
    }
    const bool hasValid = ability.has(QStringLiteral("ValidCards"));
    const bool hasDefined = ability.has(QStringLiteral("Defined"));
    if (!hasValid && !hasDefined) {
        reasons.append(QStringLiteral("valid:SacrificeAll.nothing-valid"));
    }
    if (hasValid && hasDefined) {
        reasons.append(QStringLiteral("param:SacrificeAll.Defined"));
    }
    if (hasDefined && !hasValid) {
        const DefinedSpec spec = DefinedSpec::parse(ability.param(QStringLiteral("Defined")));
        // Remembered / Targeted: cards an earlier link remembered or targeted (the chain check keeps them manual when
        // no earlier link produces them); each goes to its owner's graveyard from its controller's battlefield.
        const bool readable = spec.kind == DefinedSpec::Self || spec.kind == DefinedSpec::Enchanted ||
                              spec.kind == DefinedSpec::Equipped || spec.kind == DefinedSpec::Remembered ||
                              spec.kind == DefinedSpec::Targeted;
        if (!readable) {
            // checkLinkParams may already have named it as defined:SacrificeAll.<form>.
            const QString reason = QStringLiteral("defined:SacrificeAll.") + spec.form;
            if (!reasons.contains(reason)) {
                reasons.append(reason);
            }
        }
    }
    if (ability.has(QStringLiteral("Controller")) &&
        ability.param(QStringLiteral("Controller")).trimmed() != QLatin1String("You")) {
        reasons.append(QStringLiteral("param:SacrificeAll.Controller"));
    }
    // Defined$ Targeted reads the target of an EARLIER link (checkLinkParams keeps a link with its own ValidTgts$
    // manual, as "defined:SacrificeAll.with-ValidTgts").
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:SacrificeAll"));
    }
    return reasons;
}

} // namespace

void registerZoneAllChecks(EffectRegistry &registry)
{
    EffectCheck change;
    change.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkChangeZoneAll(ability, playerChosen, nullptr);
    };
    change.checkWithSvars = checkChangeZoneAll;
    change.changesHand = true;
    change.changesBoard = true;
    registry.add(QStringLiteral("ChangeZoneAll"), change);

    EffectCheck sacrifice;
    sacrifice.check = checkSacrificeAll;
    sacrifice.changesBoard = true;
    registry.add(QStringLiteral("SacrificeAll"), sacrifice);
}

} // namespace rules
