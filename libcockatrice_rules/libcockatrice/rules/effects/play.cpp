// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Play: the support side. The resolve side is game/effects/play_handler.cpp in the network library.
// Casts (or copies and casts) remembered card(s) without paying their mana costs by putting them (or token copies)
// onto the controller's stack for normal resolution.

#include "../chain_reads.h"
#include "../check_context.h"
#include "../cost.h"
#include "../cost_payment.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../refusal_reason.h"
#include "../target_spec.h"
#include "../valid_selector.h"

#include <QSet>
#include <algorithm>

namespace rules
{

namespace
{

bool validPlayZones(const QString &text)
{
    static const QSet<QString> zones = {"Exile", "Graveyard", "Hand", "Library", "Command", "None"};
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
    // `SpellAbility.Land`: playing a land is the one non-spell play, so the card must be a land. Any other property
    // of a bare SpellAbility (an ability kind, not a card fact) is not read.
    if (base == QLatin1String("SpellAbility")) {
        return dot >= 0 && text.mid(dot + 1) == QLatin1String("Land") ? QStringLiteral("Card.Land") : QString();
    }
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

/// Whether the numeric test @p sel reads (X, Y, Z or another SVar name) can be worked out from @p svars.
bool playSAVarComputable(const ValidSelector &sel, const QMap<QString, QString> *svars)
{
    return !sel.usesX() ||
           (svars && svars->contains(sel.xVar) && CountExpr::parseAmount(sel.xVar, *svars).isSupported());
}

bool validPlaySA(const QString &text, const QMap<QString, QString> *svars)
{
    // REMEMBERED-PLAY: `Base.props` alternatives read as selectors; a numeric test (X, Y, Z, ...) only when the
    // face's SVar it names is computable.
    if (text.contains(QLatin1Char('.'))) {
        for (const QString &part : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            const QString selector = playSASelector(part);
            if (selector.isEmpty()) {
                return false;
            }
            const ValidSelector sel =
                ValidSelector::parse(selector, {.allowX = true, .allowY = true, .allowNamedVar = true});
            if (!sel.isSupported() || !playSAVarComputable(sel, svars)) {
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

/// PLAY-NAMED-RANDOM: the Names: form of AnySupportedCard$ with a random free copy and nothing else naming a card.
bool playNamedRandom(const ScriptAbility &ability)
{
    const QString pool = ability.param(QStringLiteral("AnySupportedCard")).trimmed();
    if (!pool.startsWith(QLatin1String("Names:")) ||
        pool.mid(6).split(QLatin1Char(','), Qt::SkipEmptyParts).isEmpty() ||
        ability.param(QStringLiteral("RandomCopied")).trimmed() != QLatin1String("True") ||
        ability.param(QStringLiteral("CopyCard")).trimmed() != QLatin1String("True") ||
        ability.param(QStringLiteral("WithoutManaCost")).trimmed() != QLatin1String("True")) {
        return false;
    }
    for (const char *other : {"Defined", "Valid", "ValidZone", "ValidTgts", "TgtZone", "Amount", "ValidSA",
                              "Controller", "CopyFromChosenName", "AllowRepeats", "RandomNum", "ChoiceNum"}) {
        if (ability.has(QString::fromLatin1(other))) {
            return false;
        }
    }
    return true;
}

QStringList checkPlay(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    // T5A-VALIDTGTS-CARRIED: a targeted Play draws one arrow for the card it casts, so its count is the link's
    // own ("target card in a graveyard" is TargetMin$ 1 / TargetMax$ 1 by default).
    QSet<QString> allowed = {"WithoutManaCost",
                             "Controller",
                             "CopyCard",
                             "Defined",
                             "Valid",
                             "ValidZone",
                             "ValidSA",
                             "Amount",
                             "SuspendCast",
                             "ForgetPlayed",
                             "RememberObjects",
                             "ReplaceGraveyard",
                             "ValidTgts",
                             "TgtZone",
                             "RememberPlayed",
                             "Destination",
                             "PlayCost",
                             "ShowCards",
                             "CopyFromChosenName",
                             "Mandatory",
                             "ImprintPlayed",
                             "ForgetRemembered",
                             "AllowRepeats",
                             "ManaConversion",
                             "ShowCardToActivator",
                             "PlayRaiseCost",
                             "PlayReduceCost",
                             "ReplaceGraveyardValid"};
    // PLAY-NAMED-RANDOM: `AnySupportedCard$ Names:A,B,C | RandomCopied$ True | CopyCard$ True | WithoutManaCost$ True`
    // casts a free copy of one of the named cards picked at random (Tibalt the Chaotic). Type-pool forms stay manual.
    const bool namedRandom = playNamedRandom(ability);
    if (namedRandom) {
        allowed.insert(QStringLiteral("AnySupportedCard"));
        allowed.insert(QStringLiteral("RandomCopied"));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        allowed.insert(QStringLiteral("TargetMin"));
        allowed.insert(QStringLiteral("TargetMax"));
        allowed.insert(QStringLiteral("TgtPrompt"));
    }
    // KW-SUSPEND: the face's SVars let a ConditionCheckSVar$ gate (the suspend cast's "last counter removed") be read.
    // NOTED-PLAY: `Defined$ RememberedLKI | CopyCard$ True` copies the cards this chain remembered, or the card noted
    // on the source permanent, wherever the original is now (so ZoneRegardless$ says nothing more).
    const bool noted = ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("RememberedLKI") &&
                       ability.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True");
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (noted) {
        settle(reasons, RefusalReason::param(QStringLiteral("Play"), QStringLiteral("ZoneRegardless")));
        settle(reasons, RefusalReason::defined(QStringLiteral("Play"), QStringLiteral("RememberedLKI")));
    }
    // Defined$ Remembered is validated below rather than as a player name; a filter the shared selector reads
    // (`Remembered.!ChosenCard`: everything remembered but the card a ChooseCard chose) is the same subject.
    const QString playDefinedForm = ability.param(QStringLiteral("Defined")).trimmed();
    const DefinedSpec playDefined = DefinedSpec::parse(playDefinedForm);
    // Only the one remembered list, filtered or not: a union (`Remembered & Imprinted`) would drop its other parts.
    if (playDefined.isSupported() && playDefined.kind == DefinedSpec::Remembered) {
        settle(reasons, RefusalReason::defined(QStringLiteral("Play"), playDefinedForm));
    }
    // Amount$ All is validated below rather than as an integer.
    if (ability.param(QStringLiteral("Amount")).trimmed() == QLatin1String("All")) {
        settle(reasons, RefusalReason::expr(QStringLiteral("Play"), QStringLiteral("Amount")));
    }
    // Z6: `Mandatory$ True` is Play's default (no may question); it can't sit beside Optional$.
    if (ability.has(QStringLiteral("Mandatory")) &&
        (ability.param(QStringLiteral("Mandatory")).trimmed() != QLatin1String("True") ||
         ability.has(QStringLiteral("Optional")))) {
        reasons.append(QStringLiteral("param:Play.Mandatory"));
    }

    // PLAY-PAY: a cast that keeps its mana cost (WithoutManaCost$ absent or False) moves the card (or the copy) to the
    // stack like a free one; the caster pays by hand. `PlayCost$` names an alternative cost instead of the mana cost:
    // the cast is automated the same way and the payment stays the caster's. Only an unreadable WithoutManaCost$ value
    // is refused.
    {
        const QString free = ability.param(QStringLiteral("WithoutManaCost")).trimmed();
        const bool ok = free == QLatin1String("True") || !ability.has(QStringLiteral("WithoutManaCost")) ||
                        free == QLatin1String("False");
        if (!ok) {
            reasons.append(QStringLiteral("param:Play.WithoutManaCost"));
        }
    }
    // COPY-FROM-NAME: `CopyFromChosenName$ True` copies the card with the name chosen earlier (NameCard) and casts the
    // copy; nothing else names what to cast.
    {
        const QString chosen = ability.param(QStringLiteral("CopyFromChosenName")).trimmed();
        if (ability.has(QStringLiteral("CopyFromChosenName")) && chosen != QLatin1String("True") &&
            chosen != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:Play.CopyFromChosenName"));
        } else if (chosen == QLatin1String("True") &&
                   (ability.has(QStringLiteral("Defined")) || ability.has(QStringLiteral("Valid")) ||
                    ability.has(QStringLiteral("ValidZone")) || ability.has(QStringLiteral("ValidTgts")))) {
            reasons.append(QStringLiteral("param:Play.CopyFromChosenName"));
        }
    }
    // SHOW-CARDS: what the cast window shows the caster (`Card.IsRemembered`). Display only: it changes no rule, so a
    // readable selector is accepted and the server has nothing to do with it.
    if (ability.has(QStringLiteral("ShowCards"))) {
        const QString show = ability.param(QStringLiteral("ShowCards")).trimmed();
        if (show.isEmpty() ||
            !ValidSelector::parse(show, {.allowX = true, .allowY = true, .allowNamedVar = true}).isSupported()) {
            reasons.append(QStringLiteral("param:Play.ShowCards"));
        }
    }
    // PLAY-CONTROLLER: another player casts the remembered card(s): the player an earlier ChoosePlayer picked, one
    // the offered trigger names, the owner/controller of the remembered cards, or the player an earlier link
    // targeted (script_support.cpp checks the chain has them). The pool, copy and targeted forms are the same cast by
    // that player, so they are accepted here too; a suspended cast stays manual.
    if (ability.has(QStringLiteral("Controller")) &&
        ability.param(QStringLiteral("Controller")).trimmed() != QLatin1String("You")) {
        const PlayerSpec who = PlayerSpec::parse(ability.param(QStringLiteral("Controller")).trimmed());
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        const QString valid = ability.param(QStringLiteral("Valid")).trimmed();
        const bool remembered = defined.startsWith(QLatin1String("Remembered")) ||
                                (defined.isEmpty() && namesTerm(valid, QStringLiteral("IsRemembered")));
        bool kindOk = false;
        if (who.usesTriggered()) {
            kindOk = true; // the offered trigger must record that player (script_support.cpp)
        } else {
            switch (who.kind) {
                case PlayerSpec::Kind::ChosenPlayer:
                    kindOk = playerChosen;
                    break;
                case PlayerSpec::Kind::TargetedPlayer:
                case PlayerSpec::Kind::TargetedController:
                case PlayerSpec::Kind::TargetedOwner:
                    kindOk = true; // an earlier link must have targeted (script_support.cpp)
                    break;
                case PlayerSpec::Kind::RememberedOwner:
                case PlayerSpec::Kind::RememberedController:
                    kindOk = remembered; // they read the cards this chain remembered
                    break;
                case PlayerSpec::Kind::RememberedPlayer:
                    kindOk =
                        true; // a RepeatEach pass supplies the player (the loop's own rewrite of RememberedController)
                    break;
                default:
                    break;
            }
        }
        if (!kindOk || ability.has(QStringLiteral("SuspendCast"))) {
            reasons.append(QStringLiteral("param:Play.Controller"));
        }
    }
    // KW-SUSPEND: the synthetic flag CardScript::parse writes on the suspend cast; it marks the card for haste.
    if (ability.has(QStringLiteral("SuspendCast")) &&
        ability.param(QStringLiteral("SuspendCast")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Play.SuspendCast"));
    }
    // REMEMBER-SAME: `RememberObjects$ Remembered` puts the already remembered cards back into the set they are
    // in, so it changes nothing. Any other value names objects the Play handler does not store.
    if (ability.has(QStringLiteral("RememberObjects")) &&
        ability.param(QStringLiteral("RememberObjects")).trimmed() != QLatin1String("Remembered")) {
        reasons.append(QStringLiteral("param:Play.RememberObjects"));
    }
    // FORGET-PLAYED: the cast card leaves Remembered, so later Remembered links only see what was not cast.
    if (ability.has(QStringLiteral("ForgetPlayed")) &&
        ability.param(QStringLiteral("ForgetPlayed")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Play.ForgetPlayed"));
    }
    // FORGET-REMEMBERED: the cast card leaves Remembered as well (the same drop under its other name).
    if (ability.has(QStringLiteral("ForgetRemembered")) &&
        ability.param(QStringLiteral("ForgetRemembered")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Play.ForgetRemembered"));
    }
    // PLAY-IMPRINTED: the cast cards are kept on the source for a later Defined$ Imprinted or condition gate.
    if (ability.has(QStringLiteral("ImprintPlayed")) &&
        ability.param(QStringLiteral("ImprintPlayed")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("param:Play.ImprintPlayed"));
    }
    // PLAY-REMEMBER: `RememberPlayed$ True` leaves the cast cards in Remembered for the later links (an empty list
    // when nothing was cast). The cards must come from somewhere other than Remembered itself (a Remembered pool
    // would stay in the list). A cast copy is a token made while the plan runs: it is remembered once it exists
    // (the resolver pauses before the first link that reads it, TOKEN-MEMORY), so CopyCard$ is allowed.
    if (ability.has(QStringLiteral("RememberPlayed"))) {
        const bool fromRemembered = ability.param(QStringLiteral("Defined")).trimmed() == QLatin1String("Remembered") ||
                                    ability.param(QStringLiteral("Valid")).contains(QLatin1String("IsRemembered"));
        if (ability.param(QStringLiteral("RememberPlayed")).trimmed() != QLatin1String("True") || fromRemembered ||
            ability.param(QStringLiteral("CopyFromChosenName")).trimmed() == QLatin1String("True")) {
            reasons.append(QStringLiteral("param:Play.RememberPlayed"));
        }
    }
    // PLAY-REPLACE-GRAVEYARD: "if the spell would go to a graveyard, exile it instead". Only `Exile` on a cast of the
    // card itself is automated; a copy (never reaches a graveyard as a card) stays manual.
    if (ability.has(QStringLiteral("ReplaceGraveyard")) &&
        (ability.param(QStringLiteral("ReplaceGraveyard")).trimmed() != QLatin1String("Exile") ||
         ability.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True") ||
         ability.param(QStringLiteral("CopyFromChosenName")).trimmed() == QLatin1String("True"))) {
        reasons.append(QStringLiteral("param:Play.ReplaceGraveyard"));
    }
    // PLAY-REPLACE-GRAVEYARD-VALID: only the cast cards the selector matches are exiled instead of graveyarded. The
    // resolve judges it against the cast card, so the selector must be one it can read.
    if (ability.has(QStringLiteral("ReplaceGraveyardValid"))) {
        const QString replaceValid = ability.param(QStringLiteral("ReplaceGraveyardValid")).trimmed();
        if (ability.param(QStringLiteral("ReplaceGraveyard")).trimmed() != QLatin1String("Exile") ||
            ability.param(QStringLiteral("CopyCard")).trimmed() == QLatin1String("True") ||
            ability.param(QStringLiteral("CopyFromChosenName")).trimmed() == QLatin1String("True") ||
            !ValidSelector::parse(replaceValid).isSupported()) {
            reasons.append(QStringLiteral("param:Play.ReplaceGraveyardValid"));
        }
    }
    // PLAY-REPEATS: the same card is cast several times. Each cast must be a copy (a real card can only be cast
    // once), so AllowRepeats$ True only rides along with CopyCard$ True; the resolve repeats the picked cards.
    if (ability.has(QStringLiteral("AllowRepeats"))) {
        const QString repeats = ability.param(QStringLiteral("AllowRepeats")).trimmed();
        if ((repeats != QLatin1String("True") && repeats != QLatin1String("False")) ||
            (repeats == QLatin1String("True") &&
             ability.param(QStringLiteral("CopyCard")).trimmed() != QLatin1String("True"))) {
            reasons.append(QStringLiteral("param:Play.AllowRepeats"));
        }
    }
    // PLAY-CONVERSION: what the caster may spend the cost as. The caster pays by hand, so a readable
    // ManaConversion$ changes nothing the server does; an unreadable one stays manual.
    if (ability.has(QStringLiteral("ManaConversion")) &&
        !ManaConversion::parse(ability.param(QStringLiteral("ManaConversion")).trimmed())) {
        reasons.append(QStringLiteral("param:Play.ManaConversion"));
    }
    // SHOW-CARD-TO-ACTIVATOR: display only, the card is shown to the player casting it (a cast card is public on
    // the stack anyway), so the server has nothing to do.
    if (ability.has(QStringLiteral("ShowCardToActivator"))) {
        const QString show = ability.param(QStringLiteral("ShowCardToActivator")).trimmed();
        if (show != QLatin1String("True") && show != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:Play.ShowCardToActivator"));
        }
    }
    // PLAY-COST-MODIFIERS: an extra or reduced cost the caster pays by hand with the rest of the cost; a readable
    // one changes nothing the server computes, an unreadable one stays manual.
    if (ability.has(QStringLiteral("PlayRaiseCost"))) {
        const Cost extra = Cost::parse(ability.param(QStringLiteral("PlayRaiseCost")).trimmed());
        if (extra.empty || !extra.unknownTokens.isEmpty()) {
            reasons.append(QStringLiteral("param:Play.PlayRaiseCost"));
        }
    }
    if (ability.has(QStringLiteral("PlayReduceCost"))) {
        bool ok = false;
        const int reduce = ability.param(QStringLiteral("PlayReduceCost")).trimmed().toInt(&ok);
        if (!ok || reduce < 0) {
            reasons.append(QStringLiteral("param:Play.PlayReduceCost"));
        }
    }
    if (ability.has(QStringLiteral("CopyCard"))) {
        const QString val = ability.param(QStringLiteral("CopyCard")).trimmed();
        if (val != QLatin1String("True") && val != QLatin1String("False")) {
            reasons.append(QStringLiteral("param:Play.CopyCard"));
        }
    }

    // PLAY-TARGETED: `ValidTgts$` + `TgtZone$ Graveyard|Exile` targets the card to cast in that zone. It stands in for
    // Defined$ / Valid$; a copy or a target count other than one stays manual. A player target instead pools that
    // player's cards (`Valid$ ...TargetedPlayerCtrl`), read like any other zone pool.
    const TargetSpec playTarget = ability.has(QStringLiteral("ValidTgts"))
                                      ? TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")), true)
                                      : TargetSpec{};
    const bool targetedPlay = ability.has(QStringLiteral("ValidTgts")) && playTarget.players == TargetSpec::None;
    const bool targetedPlayerPlay = ability.has(QStringLiteral("ValidTgts")) && playTarget.players != TargetSpec::None;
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
        if (!ValidSelector::parse(ability.param(QStringLiteral("ValidTgts")), {.allowX = true}).isSupported()) {
            reasons.append(QStringLiteral("param:Play.ValidTgts"));
        }
    } else if (targetedPlayerPlay) {
        if (!playTarget.isSupported()) {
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
        const ValidSelector sel = ValidSelector::parse(valid, {.allowX = true, .allowY = true, .allowNamedVar = true});
        const bool badX = sel.isSupported() && !playSAVarComputable(sel, svars);
        if (ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Remembered") ||
            !valid.contains(QLatin1String("IsRemembered")) || valid.contains(QLatin1String("!IsRemembered")) ||
            !sel.isSupported() || badX) {
            reasons.append(QStringLiteral("param:Play.source"));
        }
    } else if (hasDefined) {
        const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
        // PLAY-SELF: the source card, wherever it sits. PLAY-EXILE: the cards kept on the source or chosen earlier.
        // PLAY-LINKS: the top of the library, the trigger's card, the source's attachments and an earlier target are
        // named by the context (the shared Defined resolver reads them).
        static const QSet<QString> stored = {"Self",          "ChosenCard", "Imprinted", "ExiledWith", "TopOfLibrary",
                                             "TriggeredCard", "Enchanted",  "Equipped",  "Targeted"};
        // PLAY-REMEMBERED-EXILED-WITH: the remembered cards that are still exiled with the source (Spell Queller).
        const bool rememberedExiledWith = defined == QLatin1String("Remembered.ExiledWithSource");
        if (stored.contains(defined) || rememberedExiledWith) {
            settle(reasons, RefusalReason::defined(QStringLiteral("Play"), defined));
        } else if (defined.startsWith(QLatin1String("ValidExile "))) {
            // PLAY-VALIDEXILE: a pool of the cards in exile the selector accepts (Spellweaver Helix casts an
            // imprinted card that does not share a name with the triggering spell). The shared Defined resolver
            // reads the pool; only exile is read, and the selector must be fully understood.
            const DefinedSpec spec = DefinedSpec::parse(defined);
            settle(reasons, RefusalReason::defined(QStringLiteral("Play"), defined));
            if (spec.kind != DefinedSpec::ValidZone || spec.zone != QLatin1String("Exile") || !spec.isSupported()) {
                reasons.append(QStringLiteral("defined:Play.") + defined);
            }
        } else if ((!defined.startsWith(QLatin1String("Remembered")) || defined.contains(QLatin1Char('&'))) && !noted) {
            const QString reason = QStringLiteral("defined:Play.") + defined;
            if (!reasons.contains(reason)) {
                reasons.append(reason);
            }
        }
    } else if (hasValid) {
        const QString valid = ability.param(QStringLiteral("Valid")).trimmed();
        const ValidSelector sel = ValidSelector::parse(valid, {.allowX = true, .allowY = true, .allowNamedVar = true});
        // `cmcLEX` / `cmcLEY`: the SVar the test names must be computable (trigger values are judged in
        // script_support).
        const bool badX = sel.isSupported() && !playSAVarComputable(sel, svars);
        if (!sel.isSupported() || badX) {
            reasons.append(QStringLiteral("param:Play.Valid"));
        } else if (namesTerm(valid, QStringLiteral("IsImprinted"))) {
            // PLAY-IMPRINTED: the cards kept (imprinted) on the source or by this resolve's earlier link, still in the
            // named zone. The ValidZone$ is required (a bare form would search every zone). ExiledWithSource is the
            // same store when it is positive and only exile is read; a negated form stays manual.
            static const QSet<QString> imprintZones = {"Hand", "Graveyard", "Exile"};
            const QStringList zones = ability.param(QStringLiteral("ValidZone")).split(QLatin1Char(','));
            const bool zonesOk = ability.has(QStringLiteral("ValidZone")) &&
                                 std::all_of(zones.begin(), zones.end(),
                                             [](const QString &z) { return imprintZones.contains(z.trimmed()); });
            const bool exiledWithOk = !valid.contains(QLatin1String("ExiledWithSource")) ||
                                      (namesTerm(valid, QStringLiteral("ExiledWithSource")) &&
                                       ability.param(QStringLiteral("ValidZone")).trimmed() == QLatin1String("Exile"));
            if (!zonesOk || !exiledWithOk || namesTerm(valid, QStringLiteral("IsRemembered"))) {
                reasons.append(QStringLiteral("param:Play.Valid"));
            }
        } else if (!namesTerm(valid, QStringLiteral("IsRemembered"))) {
            // REMEMBERED-PLAY: a zone pool (Baral's Expertise). The caster's own zones (and, for the player-relative
            // selectors, another player's) are searched, so the selector (or every ValidSA$ alternative) has to say
            // whose card it is, or name a player the chain knows. Library pools stay manual (hidden order).
            const QStringList zones = ability.param(QStringLiteral("ValidZone")).split(QLatin1Char(','));
            static const QSet<QString> poolZones = {"Hand", "Graveyard", "Exile", "Command"};
            // PLAY-EXILED-WITH: `ExiledWithSource` names the cards this source's exiled-with records hold, so only
            // exile can be searched; the caster need not own them.
            // A negated `!ExiledWithSource`, or one with any pool but exile, stays manual.
            const bool mentionsExiledWith = valid.contains(QLatin1String("ExiledWithSource"));
            const bool exiledWith = namesTerm(valid, QStringLiteral("ExiledWithSource")) &&
                                    ability.param(QStringLiteral("ValidZone")).trimmed() == QLatin1String("Exile");
            const bool zonesOk = std::all_of(zones.begin(), zones.end(),
                                             [](const QString &z) { return poolZones.contains(z.trimmed()); });
            // Exile is public (face-down cards are skipped) and another player's exiled card can be cast, so an
            // exile-only pool needs no ownership term.
            const bool exileOnly = !zones.isEmpty() && std::all_of(zones.begin(), zones.end(), [](const QString &z) {
                return z.trimmed() == QLatin1String("Exile");
            });
            const QString sa = ability.param(QStringLiteral("ValidSA"));
            // Self is the source card; the player-relative terms name whose zone is searched (the server reads
            // them from the plan context), so they need no YouOwn.
            const bool namesPlayer =
                namesTerm(valid, QStringLiteral("Self")) || namesTerm(valid, QStringLiteral("TargetedPlayerCtrl")) ||
                namesTerm(valid, QStringLiteral("TargetedPlayerOwn")) ||
                valid.contains(QLatin1String("ControlledBy ")) || valid.contains(QLatin1String("OwnedBy ")) ||
                valid.contains(QLatin1String("Targeted."));
            // `Controller$ You`: the caster is the player whose pool is searched (Twinning Glass casts from the
            // caster's own hand), so the selector needs no YouOwn of its own.
            const bool casterPool = ability.param(QStringLiteral("Controller")).trimmed() == QLatin1String("You");
            bool own = exiledWith || namesPlayer || exileOnly || casterPool ||
                       valid.contains(QLatin1String("YouOwn")) || valid.contains(QLatin1String("YouCtrl"));
            if (!own && !sa.isEmpty()) {
                own = true;
                for (const QString &part : sa.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                    own = own && (part.contains(QLatin1String("YouOwn")) || part.contains(QLatin1String("YouCtrl")));
                }
            }
            // PLAY-POOL-OWNER: a selector that names nobody searches the caster's own zones ("cast a spell with
            // suspend from your hand"); the handler stops at the caster for such a pool. A ValidSA$ pool keeps
            // naming you through its alternatives above.
            const bool unqualified = !exiledWith && !namesPlayer && sa.isEmpty() &&
                                     !valid.contains(QLatin1String("YouOwn")) &&
                                     !valid.contains(QLatin1String("YouCtrl"));
            if ((!own && !unqualified) || !zonesOk || (mentionsExiledWith && !exiledWith)) {
                reasons.append(QStringLiteral("param:Play.Valid"));
            }
        }
    } else if (namedRandom) {
        // the card is picked by the server from the names
    } else if (ability.param(QStringLiteral("CopyFromChosenName")).trimmed() != QLatin1String("True") &&
               !(ability.param(QStringLiteral("Defined")).isEmpty() && !ability.has(QStringLiteral("Valid")) &&
                 !ability.has(QStringLiteral("ValidZone")) && !ability.has(QStringLiteral("ValidTgts")) &&
                 !ability.has(QStringLiteral("TgtZone")) && !ability.has(QStringLiteral("CopyCard")))) {
        // A bare Play casts its source (or what an earlier link remembered).
        reasons.append(QStringLiteral("param:Play.source"));
    }

    if (ability.has(QStringLiteral("Destination")) &&
        ability.param(QStringLiteral("Destination")).trimmed() != QLatin1String("Battlefield")) {
        // A cast goes to the stack; only "cast it, it resolves onto the battlefield" is read.
        reasons.append(QStringLiteral("param:Play.Destination"));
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
        // T8-601: `Amount$ X` is "up to X" cards, X read from an SVar the server can work out (Wand of Wonder's roll).
        const bool computedX =
            !ok && svars && svars->contains(amt) && CountExpr::parseAmount(amt, *svars).isSupported();
        if (amt != QLatin1String("All") && !computedX && (!ok || n < 1)) {
            reasons.append(QStringLiteral("expr:Play.Amount"));
        }
    }

    reasons.removeDuplicates();
    return reasons;
}

} // namespace

namespace
{
/// A Play bound that reads the trigger's event.
void playInContext(const CheckContext &context, CheckResult &out)
{
    const ScriptAbility &ability = context.ability;
    const QMap<QString, QString> *svars = context.svars;
    // A Play's `cmcLEX` bound read from the trigger's event stands only when this trigger fills the value.
    if (svars &&
        (ability.param(QStringLiteral("Valid")).contains(QLatin1String("cmcLEX")) ||
         ability.param(QStringLiteral("ValidSA")).contains(QLatin1String("cmcLEX"))) &&
        !detail::triggerValuesAvailable(CountExpr::parseAmount(QStringLiteral("X"), *svars), context.trigger())) {
        out.raise(QStringLiteral("param:Play.Valid"));
    }
}
} // namespace

void registerPlayChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = inContext(listCheck(checkPlay), playInContext);
    check.changesHand = true;
    check.changesBoard = true;
    registry.add(QStringLiteral("Play"), check);
}

} // namespace rules
