// Play: the support side. The resolve side is game/effects/play_handler.cpp in the network library.
// Casts (or copies and casts) remembered card(s) without paying their mana costs by putting them (or token copies)
// onto the controller's stack for normal resolution.

#include "../count_expr.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../valid_selector.h"

#include <QRegularExpression>
#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{

bool validPlayZones(const QString &text)
{
    static const QSet<QString> zones = {"Exile", "Graveyard", "Hand", "Library"};
    const QStringList parts = text.trimmed().split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (parts.isEmpty()) {
        return false;
    }
    for (const QString &part : parts) {
        if (!zones.contains(part.trimmed())) {
            return false;
        }
    }
    return true;
}

} // namespace

/// REMEMBERED-PLAY: one `ValidSA$` alternative (`Spell.cmcLE4`, `Instant.YouOwn`) as a card selector: `Spell` is any
/// nonland card, another base is that card type. Empty when the base is not a spell kind.
QString playSASelector(const QString &part)
{
    static const QSet<QString> bases = {"Spell",    "Instant",      "Sorcery", "Creature", "Enchantment",
                                        "Artifact", "Planeswalker", "Battle",  "Kindred"};
    const QString text = part.trimmed();
    const int dot = int(text.indexOf(QLatin1Char('.')));
    const QString base = dot < 0 ? text : text.left(dot);
    if (!bases.contains(base)) {
        return {};
    }
    const QString props = dot < 0 ? QString() : text.mid(dot + 1);
    if (base == QLatin1String("Spell")) {
        return props.isEmpty() ? QStringLiteral("Card.nonLand") : QStringLiteral("Card.nonLand+") + props;
    }
    return text;
}

namespace
{

bool validPlaySA(const QString &text, const QMap<QString, QString> *svars)
{
    // REMEMBERED-PLAY: `Base.props` alternatives read as selectors; X only when the face's SVar X is computable.
    if (text.contains(QLatin1Char('.'))) {
        for (const QString &part : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString selector = playSASelector(part);
            if (selector.isEmpty()) {
                return false;
            }
            const ValidSelector sel = ValidSelector::parse(selector, true);
            if (!sel.isSupported()) {
                return false;
            }
            if (sel.usesX() && (!svars || sel.xVar != QLatin1String("X") || !svars->contains(QStringLiteral("X")) ||
                                !CountExpr::parseAmount(QStringLiteral("X"), *svars).isSupported())) {
                return false;
            }
        }
        return true;
    }
    static const QSet<QString> allowed = {"Spell",    "Instant",      "Sorcery", "Creature", "Enchantment",
                                          "Artifact", "Planeswalker", "Battle",  "Kindred"};
    const QStringList parts = text.trimmed().split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (parts.isEmpty()) {
        return false;
    }
    for (const QString &part : parts) {
        if (!allowed.contains(part.trimmed())) {
            return false;
        }
    }
    return true;
}

QStringList checkPlay(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"WithoutManaCost",  "Controller", "CopyCard", "Defined",       "Valid",
                                          "ValidZone",        "ValidSA",    "Amount",   "SuspendCast",   "ForgetPlayed",
                                          "ReplaceGraveyard", "ValidTgts",  "TgtZone",  "RememberPlayed"};
    // KW-SUSPEND: the face's SVars let a ConditionCheckSVar$ gate (the suspend cast's "last counter removed") be read.
    // NOTED-PLAY: `Defined$ RememberedLKI | CopyCard$ True` copies the cards this chain remembered, or the card noted
    // on the source permanent, wherever the original is now (so ZoneRegardless$ says nothing more).
    const bool noted = ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("RememberedLKI") &&
                       ability.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True");
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (noted) {
        reasons.removeAll(QStringLiteral("param:Play.ZoneRegardless"));
        reasons.removeAll(QStringLiteral("defined:Play.RememberedLKI"));
    }
    // Defined$ Remembered is validated below rather than as a player name.
    reasons.removeAll(QStringLiteral("defined:Play.Remembered"));
    // Amount$ All is validated below rather than as an integer.
    if (ability.param(QStringLiteral("Amount")).trimmed() == QLatin1String("All")) {
        reasons.removeAll(QStringLiteral("expr:Play.Amount"));
    }

    // PLAY-PAY: a cast that keeps its mana cost (WithoutManaCost$ absent or False) moves the card to the stack like a
    // free one; the caster pays by hand. A copy is only ever made free, so it needs WithoutManaCost$ True.
    {
        const QString free = ability.param(QStringLiteral("WithoutManaCost")).trimmed();
        const bool copy = ability.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True");
        const bool ok = free == QLatin1String("True") ||
                        (!copy && (!ability.has(QStringLiteral("WithoutManaCost")) || free == QLatin1String("False")));
        if (!ok) {
            reasons.append(QStringLiteral("param:Play.WithoutManaCost"));
        }
    }
    // PLAY-CONTROLLER: another player casts the remembered card(s): the player an earlier ChoosePlayer picked or one
    // the offered trigger names (script_support.cpp checks the chain has them). Copies, arrowed, suspended and pool
    // casts, and any other form of player, stay manual.
    if (ability.has(QStringLiteral("Controller")) &&
        ability.param(QStringLiteral("Controller")).trimmed() != QLatin1String("You")) {
        const PlayerSpec who = PlayerSpec::parse(ability.param(QStringLiteral("Controller")).trimmed());
        const bool kindOk = (who.kind == PlayerSpec::Kind::ChosenPlayer && playerChosen) ||
                            who.kind == PlayerSpec::Kind::TriggeredPlayer ||
                            who.kind == PlayerSpec::Kind::TriggeredActivator ||
                            who.kind == PlayerSpec::Kind::TriggeredCardController;
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        const bool remembered =
            defined == QLatin1String("Remembered") ||
            (defined.isEmpty() && ability.param(QStringLiteral("Valid")).contains(QLatin1String("IsRemembered")));
        if (!kindOk || !remembered || ability.has(QStringLiteral("ValidTgts")) ||
            ability.has(QStringLiteral("SuspendCast")) ||
            ability.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True")) {
            reasons.append(QStringLiteral("param:Play.Controller"));
        }
    }
    // KW-SUSPEND: the synthetic flag CardScript::parse writes on the suspend cast; it marks the card for haste.
    if (ability.has(QStringLiteral("SuspendCast")) &&
        ability.param(QStringLiteral("SuspendCast")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Play.SuspendCast"));
    }
    // FORGET-PLAYED: the cast card leaves Remembered, so later Remembered links only see what was not cast.
    if (ability.has(QStringLiteral("ForgetPlayed")) &&
        ability.param(QStringLiteral("ForgetPlayed")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Play.ForgetPlayed"));
    }
    // PLAY-REMEMBER: `RememberPlayed$ True` leaves the cast cards in Remembered for the later links (an empty list
    // when nothing was cast). The cards must come from somewhere other than Remembered itself (a Remembered pool
    // would stay in the list), and a copy is a token that does not exist while the chain is planned.
    if (ability.has(QStringLiteral("RememberPlayed"))) {
        const bool fromRemembered = ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") ||
                                    ability.param(QStringLiteral("Valid")).contains(QLatin1String("IsRemembered"));
        if (ability.param(QStringLiteral("RememberPlayed")).trimmed() != QLatin1String("True") || fromRemembered ||
            ability.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True")) {
            reasons.append(QStringLiteral("param:Play.RememberPlayed"));
        }
    }
    // PLAY-REPLACE-GRAVEYARD: "if the spell would go to a graveyard, exile it instead". Only `Exile` on a cast of the
    // card itself is automated; a copy (never reaches a graveyard as a card) and a per-type filter stay manual.
    if (ability.has(QStringLiteral("ReplaceGraveyard")) &&
        (ability.param(QStringLiteral("ReplaceGraveyard")).trimmed() != QLatin1String("Exile") ||
         ability.has(QStringLiteral("ReplaceGraveyardValid")) ||
         ability.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:Play.ReplaceGraveyard"));
    }
    if (ability.has(QStringLiteral("CopyCard"))) {
        const QString val = ability.param(QStringLiteral("CopyCard")).trimmed();
        if (val != QLatin1String("True") && val != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:Play.CopyCard"));
        }
    }

    // PLAY-TARGETED: `ValidTgts$` + `TgtZone$ Graveyard|Exile` targets the card to cast in that zone. It stands in for
    // Defined$ / Valid$; a copy, a player target, or a target count other than one stays manual.
    const bool targetedPlay = ability.has(QStringLiteral("ValidTgts"));
    if (targetedPlay) {
        const QString zone = ability.param(QStringLiteral("TgtZone")).trimmed();
        if (zone != QLatin1String("Graveyard") && zone != QLatin1String("Exile")) {
            reasons.append(QStringLiteral("param:Play.TgtZone"));
        }
        if (ability.has(QStringLiteral("Defined")) || ability.has(QStringLiteral("Valid")) ||
            ability.has(QStringLiteral("ValidZone")) ||
            ability.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True")) {
            reasons.append(QStringLiteral("param:Play.ValidTgts"));
        }
        if (!ValidSelector::parse(ability.param(QStringLiteral("ValidTgts")), true).isSupported()) {
            reasons.append(QStringLiteral("param:Play.ValidTgts"));
        }
    } else if (ability.has(QStringLiteral("TgtZone"))) {
        reasons.append(QStringLiteral("param:Play.TgtZone"));
    }

    const bool hasDefined = ability.has(QStringLiteral("Defined"));
    const bool hasValid = ability.has(QStringLiteral("Valid"));
    if (targetedPlay) {
        // the target is the source
    } else if (hasDefined && hasValid) {
        // PLAY-REMEMBERED-VALID: `Defined$ Remembered` with a `Valid$ ...IsRemembered` filter casts the remembered
        // cards that match (the filter only narrows them), so the pair reads like the remembered cards alone.
        const QString valid = ability.param(QStringLiteral("Valid")).trimmed();
        const ValidSelector sel = ValidSelector::parse(valid, true);
        const bool badX = sel.isSupported() && sel.usesX() &&
                          (!svars || sel.xVar != QLatin1String("X") || !svars->contains(QStringLiteral("X")) ||
                           !CountExpr::parseAmount(QStringLiteral("X"), *svars).isSupported());
        if (ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Remembered") ||
            !valid.contains(QLatin1String("IsRemembered")) || valid.contains(QLatin1String("!IsRemembered")) ||
            !sel.isSupported() || badX) {
            reasons.append(QStringLiteral("param:Play.source"));
        }
    } else if (hasDefined) {
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        // PLAY-SELF: the source card, wherever it sits. PLAY-EXILE: the cards kept on the source or chosen earlier.
        static const QSet<QString> stored = {"Self", "ChosenCard", "Imprinted", "ExiledWith"};
        if (stored.contains(defined)) {
            reasons.removeAll(QStringLiteral("defined:Play.") + defined);
        } else if (defined != QLatin1String("Remembered") && !noted) {
            reasons.append(QStringLiteral("defined:Play.") + ability.param(QStringLiteral("Defined")).trimmed());
        }
    } else if (hasValid) {
        const QString valid = ability.param(QStringLiteral("Valid")).trimmed();
        const ValidSelector sel = ValidSelector::parse(valid, true);
        // `cmcLEX`: X only when the face's SVar X is computable (the trigger's values are judged in script_support).
        const bool badX = sel.isSupported() && sel.usesX() &&
                          (!svars || sel.xVar != QLatin1String("X") || !svars->contains(QStringLiteral("X")) ||
                           !CountExpr::parseAmount(QStringLiteral("X"), *svars).isSupported());
        if (!sel.isSupported() || badX) {
            reasons.append(QStringLiteral("param:Play.Valid"));
        } else if (valid.contains(QLatin1String("IsImprinted")) && !valid.contains(QLatin1String("!IsImprinted"))) {
            // PLAY-IMPRINTED: the cards kept (imprinted) on the source or by this resolve's earlier link, still in the
            // named zone. The ValidZone$ is required (a bare form would search every zone) and ExiledWithSource, which
            // the server does not read for them, stays manual.
            static const QSet<QString> imprintZones = {"Hand", "Graveyard", "Exile"};
            const QStringList zones = ability.param(QStringLiteral("ValidZone")).split(QLatin1Char(','));
            const bool zonesOk = ability.has(QStringLiteral("ValidZone")) &&
                                 std::all_of(zones.begin(), zones.end(),
                                             [](const QString &z) { return imprintZones.contains(z.trimmed()); });
            if (!zonesOk || valid.contains(QLatin1String("ExiledWithSource")) ||
                valid.contains(QLatin1String("IsRemembered"))) {
                reasons.append(QStringLiteral("param:Play.Valid"));
            }
        } else if (!valid.contains(QLatin1String("IsRemembered"))) {
            // REMEMBERED-PLAY: a zone pool (Baral's Expertise). Only the caster's own hand, graveyard or face-up exile
            // is searched, so the selector (or every ValidSA$ alternative) has to say the card is theirs. Library pools
            // stay manual (hidden order).
            const QStringList zones = ability.param(QStringLiteral("ValidZone")).split(QLatin1Char(','));
            static const QSet<QString> poolZones = {"Hand", "Graveyard", "Exile"};
            // PLAY-EXILED-WITH: `ExiledWithSource` names the cards this source's exiled-with records hold, so only
            // exile can be searched; the caster need not own them.
            // A negated `!ExiledWithSource`, or one with any pool but exile, stays manual.
            const bool mentionsExiledWith = valid.contains(QLatin1String("ExiledWithSource"));
            static const QRegularExpression positiveExiledWith(QStringLiteral("(^|[.+,])ExiledWithSource"));
            const bool exiledWith = positiveExiledWith.match(valid).hasMatch() && !valid.contains(QLatin1Char('!')) &&
                                    ability.param(QStringLiteral("ValidZone")).trimmed() == QLatin1String("Exile");
            const bool zonesOk = std::all_of(zones.begin(), zones.end(),
                                             [](const QString &z) { return poolZones.contains(z.trimmed()); });
            const QString sa = ability.param(QStringLiteral("ValidSA"));
            bool own =
                exiledWith || valid.contains(QLatin1String("YouOwn")) || valid.contains(QLatin1String("YouCtrl"));
            if (!own && !sa.isEmpty()) {
                own = true;
                for (const QString &part : sa.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                    own = own && (part.contains(QLatin1String("YouOwn")) || part.contains(QLatin1String("YouCtrl")));
                }
            }
            if (!own || !zonesOk || (mentionsExiledWith && !exiledWith)) {
                reasons.append(QStringLiteral("param:Play.Valid"));
            }
        }
    } else {
        reasons.append(QStringLiteral("param:Play.source"));
    }

    if (ability.has(QStringLiteral("ValidZone")) && !validPlayZones(ability.param(QStringLiteral("ValidZone")))) {
        reasons.append(QStringLiteral("param:Play.ValidZone"));
    }
    if (ability.has(QStringLiteral("ValidSA")) && !validPlaySA(ability.param(QStringLiteral("ValidSA")), svars)) {
        reasons.append(QStringLiteral("param:Play.ValidSA"));
    }
    if (ability.has(QStringLiteral("Amount"))) {
        const QString amt = ability.param(QStringLiteral("Amount")).trimmed();
        bool ok = false;
        const int n = amt.toInt(&ok);
        if (amt != QLatin1String("All") && (!ok || n < 1)) {
            reasons.append(QStringLiteral("expr:Play.Amount"));
        }
    }

    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerPlayChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkPlay(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkPlay;
    check.changesHand = true;
    check.changesBoard = true;
    registry.add(QStringLiteral("Play"), check);
}

} // namespace rules
