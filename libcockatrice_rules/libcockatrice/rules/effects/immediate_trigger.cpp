// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// ImmediateTrigger: the support side. The resolve side is game/effects/immediate_trigger_handler.cpp in the network
// library. When its optional Remembered condition holds, it puts a reflexive trigger token on the controller's stack
// that resolves Execute$ on its own (letting the controller choose targets after the first half of the ability ran).

#include "../count_expr.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../link_condition.h"
#include "../player_spec.h"
#include "../script_support.h"
#include "../static_condition.h"
#include "../valid_selector.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{

bool validLiteralCompare(const QString &text)
{
    static const QRegularExpression shape(QStringLiteral("^(EQ|NE|GE|GT|LE|LT)([0-9]+)$"));
    return shape.match(text.trimmed()).hasMatch();
}

/// What the Execute$ chain, or any SVar it names, reads of the objects RememberObjects$ carries. A `Cleanup` link
/// only forgets.
struct CarriedReads
{
    bool cards = false;       ///< reads the carried cards (plain `Remembered` on a card API, `TriggerRemembered$Card*`)
    bool players = false;     ///< reads the carried players (`Defined$ Remembered` on a player API)
    bool cmc = false;         ///< reads `TriggerRemembered$CardManaCost`
    bool unsupported = false; ///< reads a carried-object form the offer does not supply (CardCounters and kin)
    bool triggerCount = false; ///< reads `TriggerCount$` (the trigger's own event amount), which carries no object
};

/// Reads the Execute$ chain of @p execute through @p svars (following the SVar names it mentions). @p carriedPlayers
/// says whether `RememberObjects$` puts players into the reflexive trigger, so a player read is judged against it.
CarriedReads carriedReads(const QString &execute, const QMap<QString, QString> &svars, bool carriedPlayers)
{
    static const QRegularExpression notWord(QStringLiteral("[^A-Za-z0-9_]+"));
    static const QRegularExpression plainRemembered(QStringLiteral("\\bRemembered\\b"));
    CarriedReads out;
    QStringList queue{execute};
    QSet<QString> seen{execute};
    while (!queue.isEmpty()) {
        const QString text = svars.value(queue.takeFirst());
        const ScriptAbility parsed = ScriptAbility::parse(text);
        out.triggerCount = out.triggerCount || text.contains(QLatin1String("TriggerCount$"));
        if (parsed.api != QLatin1String("Cleanup")) {
            const QString defined = parsed.param(QStringLiteral("Defined")).trimmed();
            if (playerDefinedApis().contains(parsed.api) && defined.startsWith(QLatin1String("Remembered"))) {
                out.players = true; // the player an earlier link remembered
            } else {
                out.cmc = out.cmc || text.contains(QLatin1String("TriggerRemembered$CardManaCost"));
                if (text.contains(plainRemembered)) {
                    out.cards = true; // `Defined$ Remembered` reads the carried cards themselves
                }
                QString rest = text;
                rest.remove(plainRemembered);
                rest.remove(QLatin1String("TriggerRemembered$CardManaCost"));
                // TriggerRemembered$<prop>: the carried cards themselves answer the list properties CountExpr
                // reads (their types, power, mana value... and a Valid selector over them).
                static const QSet<QString> cardFacts = {
                    "Amount",    "CardPower",         "CardToughness",         "CardNumColors",       "CardTypes",
                    "CardSumPT", "GreatestCardPower", "GreatestCardToughness", "GreatestCardManaCost"};
                // The property is the word right after the marker; what follows it (`/Times.2`, `.P1P1`) is
                // arithmetic or the property's own argument. Every read in the text is judged.
                static const QRegularExpression triggerRemembered(
                    QStringLiteral("TriggerRemembered\\$(Valid [^|]*|[A-Za-z]*)"));
                for (QRegularExpressionMatchIterator it = triggerRemembered.globalMatch(rest); it.hasNext();) {
                    const QString prop = it.next().captured(1);
                    if (prop.startsWith(QLatin1String("Valid ")) || cardFacts.contains(prop)) {
                        out.cards = true;
                    } else {
                        out.unsupported = true; // a fact the carried objects don't supply
                    }
                }
                rest.remove(triggerRemembered);
                if (rest.contains(QLatin1String("IsRemembered"))) {
                    out.unsupported = true; // a selector property over the carried objects
                } else if (rest.contains(QLatin1String("DelayTriggerRemembered"))) {
                    // The carried objects read as a player (`ControlledBy DelayTriggerRemembered`) or as cards.
                    if (carriedPlayers) {
                        out.players = true;
                    } else {
                        out.cards = true;
                    }
                } else if (rest.contains(QLatin1String("Remember"))) {
                    out.cards = true;
                }
            }
        }
        for (const QString &word : text.split(notWord, Qt::SkipEmptyParts)) {
            if (svars.contains(word) && !seen.contains(word)) {
                seen.insert(word);
                queue.append(word);
            }
        }
    }
    return out;
}

/// DR2j: what the server carries into the reflexive trigger for a RememberObjects$ value, split on '&'.
/// The resolve side (game/effects/immediate_trigger_handler.cpp) reads the same forms; keep the two in step.
struct CarriedObjects
{
    bool cards = false;
    bool players = false;
    bool remembered = false; ///< a Remembered family form: the carried cards' facts ride along
    bool allCarried = true;  ///< every named form is one the server carries
};

CarriedObjects carriedObjects(const QString &value)
{
    CarriedObjects out;
    for (const QString &raw : value.split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
        // `Remembered.nonLand` and kin: the filter narrows the carried objects, the base form carries them.
        const QString base = raw.trimmed().section(QLatin1Char('.'), 0, 0);
        if (base == QLatin1String("Remembered") || base == QLatin1String("RememberedCard") ||
            base == QLatin1String("RememberedLKI")) {
            out.cards = true;
            out.remembered = true;
            out.players = out.players || base == QLatin1String("Remembered");
        } else if (base == QLatin1String("Targeted") || base == QLatin1String("ParentTarget")) {
            out.cards = true;
            out.players = true;
        } else if (base == QLatin1String("TargetedPlayer") || base == QLatin1String("TriggeredPlayer") ||
                   base == QLatin1String("ChosenPlayer")) {
            out.players = true;
        } else if (base == QLatin1String("TriggeredAttacker") || base == QLatin1String("TriggeredAttackerLKICopy") ||
                   base == QLatin1String("ChosenCard") || base == QLatin1String("Sacrificed") ||
                   base == QLatin1String("Discarded")) {
            out.cards = true;
        } else {
            out.allCarried = false;
        }
    }
    return out;
}

QStringList checkImmediateTrigger(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Execute", "ConditionDefined", "ConditionPresent", "ConditionCompare",
                                          "ConditionZone", "IsPresent", "PresentCompare", "PresentZone",
                                          "PresentDefined", "RememberObjects", "RememberDiscarded", "TriggerAmount",
                                          "RememberSVarAmount",
                                          // REMEMBER-EACH: one "when you do" trigger per remembered object; the
                                          // handler builds one offer per carried object.
                                          "RememberEach",
                                          // Markers that change nothing the server does: Secondary$ True only says
                                          // the text is printed as a secondary part of the card, and
                                          // XAnnounceTitle$ is the prompt title for the X the cost announces (the
                                          // server has its own X prompt).
                                          "Secondary", "XAnnounceTitle"};
    QSet<QString> keys = allowed;
    // T5A-VALIDTGTS-CARRIED: RememberObjects$ names the link's own target, so ValidTgts$ and its count are
    // the ability's, gathered into the reflexive offer like any other remembered subject (the handler reads
    // ctx.targetCard / parentTargets). Only then are they not the trigger's own unread keys.
    bool carriesTarget = false;
    for (const QString &raw :
         ability.param(QStringLiteral("RememberObjects")).split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
        const QString base = raw.trimmed().section(QLatin1Char('.'), 0, 0);
        carriesTarget = carriesTarget || base == QLatin1String("Targeted") || base == QLatin1String("ParentTarget");
    }
    if (carriesTarget) {
        for (const char *key : {"ValidTgts", "TgtPrompt", "TargetMin", "TargetMax"}) {
            keys.insert(QString::fromLatin1(key));
        }
    }
    // t8-721: `Announce$ NumTimes` (with `AnnounceMax$`) is the count the payer announces for a `Cost$
    // Mana<..\\NumTimes>` repeat; `ConditionCheckSVar$ NumTimes` then gates the reflexive trigger on it (it reads as
    // the paid X). Both are read only when the trigger's own cost is that announced repeat, which UnlessSpec judges
    // (manaTimes). The trigger's own cost is judged by the caller (checkAbilityLinkInChain: the repeat must be this
    // count).
    const QString announced = ability.param(QStringLiteral("Announce")).trimmed();
    const bool announceRead =
        !announced.isEmpty() && svars && svars->value(announced).trimmed() == QLatin1String("Count$xPaid");
    if (announceRead) {
        for (const char *key : {"Announce", "AnnounceMax"}) {
            keys.insert(QString::fromLatin1(key));
        }
        if (ability.param(QStringLiteral("ConditionCheckSVar")).trimmed() == announced &&
            !ability.has(QStringLiteral("ConditionSVarCompare"))) {
            keys.insert(QStringLiteral("ConditionCheckSVar")); // the default gate is "one or more times"
        }
    }
    QStringList reasons = checkLinkParams(ability, keys, playerChosen);

    if (ability.has(QStringLiteral("RememberSVarAmount"))) {
        // REMEMBER-SVAR: the number an SVar holds is carried into the reflexive trigger as its RememberedNumber
        // (`Count$TriggerRememberAmount`). Only an amount the server can work out is read, and one number at a time.
        const QString name = ability.param(QStringLiteral("RememberSVarAmount")).trimmed();
        bool literal = false;
        name.toInt(&literal);
        if (name.isEmpty() || (!literal && (!svars || !CountExpr::parseAmount(name, *svars).isSupported()))) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.RememberSVarAmount"));
        }
        if (ability.has(QStringLiteral("TriggerAmount"))) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.RememberSVarAmount"));
        }
    }

    const QString execute = ability.param(QStringLiteral("Execute")).trimmed();
    if (execute.isEmpty()) {
        reasons.append(QStringLiteral("param:ImmediateTrigger.Execute"));
    } else if (svars && !svars->contains(execute)) {
        reasons.append(QStringLiteral("svar-missing:") + execute);
    }

    if (ability.has(QStringLiteral("TriggerAmount"))) {
        // The amount rides on the reflexive trigger's event and is read there from this resolve's remembered
        // values (Remembered$Amount, Count$RememberedNumber, /DivideEvenlyDown.N). Only an expression the ordinary
        // amount evaluator can parse is automated.
        const QString amount = ability.param(QStringLiteral("TriggerAmount")).trimmed();
        if (amount.isEmpty() || (svars && !CountExpr::parseAmount(amount, *svars).isSupported())) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.TriggerAmount"));
        }
    }

    const bool hasCondDef = ability.has(QStringLiteral("ConditionDefined"));
    const bool hasCondPres = ability.has(QStringLiteral("ConditionPresent"));
    const bool hasCondCmp = ability.has(QStringLiteral("ConditionCompare"));
    const bool hasCondZone = ability.has(QStringLiteral("ConditionZone"));
    if (hasCondDef || hasCondPres || hasCondCmp || hasCondZone) {
        const QString defined = ability.param(QStringLiteral("ConditionDefined")).trimmed();
        // F3-11: RememberedLKI reads the same cards, when the selector reads nothing a departed card loses.
        const bool lki = defined == QLatin1String("RememberedLKI") &&
                         LinkGate::lkiSelectorReadable(ability.param(QStringLiteral("ConditionPresent")).trimmed());
        // No ConditionDefined$: the count is over the battlefield (Forge's default), which the handler reads.
        // Only the forms the handler reads: Self, the remembered cards, ChosenCard, Imprinted and Sacrificed. An LKI
        // form also needs a selector that survives the move.
        const bool lkiForm =
            defined == QLatin1String("RememberedLKI") || defined == QLatin1String("DelayTriggerRememberedLKI");
        const DefinedSpec::Kind kind = DefinedSpec::parse(defined).kind;
        const bool handlerReads = kind == DefinedSpec::Kind::Self || kind == DefinedSpec::Kind::Remembered ||
                                  kind == DefinedSpec::Kind::ChosenCard || kind == DefinedSpec::Kind::Imprinted ||
                                  kind == DefinedSpec::Kind::Sacrificed;
        if (hasCondDef && (!handlerReads || !LinkGate::definedForm(defined) || (lkiForm && !lki))) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.ConditionDefined"));
        }
        const QString present = ability.param(QStringLiteral("ConditionPresent")).trimmed();
        const ValidSelector sel = ValidSelector::parse(present);
        // A player word beside ConditionDefined$ Remembered counts the remembered players (the shared
        // LinkCondition's rememberedPlayerForm): the handler matches the same base words.
        bool rememberedPlayer = false;
        if (defined == QLatin1String("Remembered") && !sel.isSupported()) {
            const PlayerSpec who = PlayerSpec::parse(present);
            rememberedPlayer = who.kind == PlayerSpec::Kind::Each || who.kind == PlayerSpec::Kind::Opponents ||
                               who.kind == PlayerSpec::Kind::You;
        }
        // Who controls the source is read while the chain is planned, before an earlier GainControl link has run.
        // The one shape the handler defers to the moment the offer is made (after that link ran) is exactly
        // `Self` + `Card.ControlledBy ParentTarget` with no compare or zone; any other control read stays refused.
        const bool deferredControl = defined == QLatin1String("Self") &&
                                     present == QLatin1String("Card.ControlledBy ParentTarget") && !hasCondCmp &&
                                     !hasCondZone;
        const bool controlRead = !deferredControl && present.contains(QLatin1String("ControlledBy ParentTarget"));
        if (present.isEmpty() || (!sel.isSupported() && !rememberedPlayer) || controlRead) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.ConditionPresent"));
        }
        if (hasCondCmp && !validLiteralCompare(ability.param(QStringLiteral("ConditionCompare")))) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.ConditionCompare"));
        }
        if (hasCondZone) {
            // The shared LinkCondition reads ConditionZone$ beside ConditionPresent$ (a zone the handler counts,
            // ignored when ConditionDefined$ names the objects).
            const LinkCondition condition = LinkCondition::parse(ability);
            reasons.append(condition.reasons);
            if (condition.isSupported() && !condition.present) {
                reasons.append(QStringLiteral("param:ImmediateTrigger.ConditionPresent"));
            }
        }
    }
    if (ability.has(QStringLiteral("IsPresent")) || ability.has(QStringLiteral("PresentCompare")) ||
        ability.has(QStringLiteral("PresentZone")) || ability.has(QStringLiteral("PresentDefined"))) {
        // Forge's own presence spelling on the reflexive trigger: the handler counts it like ConditionPresent$.
        // A compare, zone or defined form without the count names nothing.
        if (!ability.has(QStringLiteral("IsPresent"))) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.IsPresent"));
        } else {
            const QString present = ability.param(QStringLiteral("IsPresent")).trimmed();
            const ValidSelector sel = ValidSelector::parse(present);
            // Who controls the source is read at plan time, before an earlier GainControl link has run; only the
            // ConditionPresent$ shape above is deferred to the offer, so this spelling of the read stays refused.
            if (present.isEmpty() || !sel.isSupported() ||
                present.contains(QLatin1String("ControlledBy ParentTarget"))) {
                reasons.append(QStringLiteral("param:ImmediateTrigger.IsPresent"));
            }
            if (ability.has(QStringLiteral("PresentCompare"))) {
                ConditionCompare compare;
                if (!ConditionCompare::parse(ability.param(QStringLiteral("PresentCompare")), compare)) {
                    reasons.append(QStringLiteral("param:ImmediateTrigger.PresentCompare"));
                }
            }
            for (const QString &raw : ability.param(QStringLiteral("PresentZone")).split(QLatin1Char(','))) {
                const QString zone = raw.trimmed();
                static const QStringList zones = {"Battlefield", "Graveyard", "Exile", "Stack", "Hand", "Library"};
                if (!zone.isEmpty() && !zones.contains(zone)) {
                    reasons.append(QStringLiteral("param:ImmediateTrigger.PresentZone"));
                }
            }
            if (ability.has(QStringLiteral("PresentDefined")) &&
                !LinkGate::definedForm(ability.param(QStringLiteral("PresentDefined")).trimmed())) {
                reasons.append(QStringLiteral("param:ImmediateTrigger.PresentDefined"));
            }
        }
    }

    // RememberDiscarded$ True: the cards an earlier Discard link of this resolve remembered ride into the reflexive
    // trigger exactly like `RememberObjects$ Discarded`.
    const QString rememberDiscarded = ability.param(QStringLiteral("RememberDiscarded")).trimmed();
    const bool carriesDiscarded = rememberDiscarded == QLatin1String("True");
    if (ability.has(QStringLiteral("RememberDiscarded")) && !carriesDiscarded &&
        rememberDiscarded != QLatin1String("False")) {
        reasons.append(QStringLiteral("param:ImmediateTrigger.RememberDiscarded"));
    }

    if (ability.has(QStringLiteral("RememberObjects")) || carriesDiscarded) {
        const QString rem = ability.param(QStringLiteral("RememberObjects")).trimmed();
        // TriggeredCardLKICopy carries the spell's mana value. Any other value is accepted only when the chain never
        // reads what would be carried, or when the server carries the named objects itself (DR2j): the remembered
        // cards (Remembered, RememberedCard, RememberedLKI), the parent link's target (Targeted, ParentTarget), the
        // attacker that set the trigger off (TriggeredAttacker, TriggeredAttackerLKICopy), the card chosen earlier
        // (ChosenCard), the sacrificed / discarded cards and the named players (TargetedPlayer, TriggeredPlayer,
        // ChosenPlayer). Each is read back as `Remembered` / `TriggerRemembered$` in the chain.
        // RememberDiscarded$ True is the same carried set as `RememberObjects$ Discarded`: the cards an earlier
        // Discard link of this resolve remembered.
        // Remembered forms carry the remembered cards' mana value only with a condition on Remembered.
        CarriedObjects carried = carriedObjects(rem);
        if (carriesDiscarded) {
            carried.cards = true;
        }
        const bool carriesCmc = carried.allCarried && (carried.remembered ? hasCondDef : carried.cards);
        bool unread = true;
        if (svars) {
            const CarriedReads reads = carriedReads(execute, *svars, carried.players);
            unread = reads.unsupported || (reads.cards && !(carried.allCarried && carried.cards)) ||
                     (reads.players && !(carried.allCarried && carried.players)) || (reads.cmc && !carriesCmc);
        }
        if ((rem != QLatin1String("TriggeredCardLKICopy") || carriesDiscarded) && unread) {
            reasons.append(ability.has(QStringLiteral("RememberObjects"))
                               ? QStringLiteral("param:ImmediateTrigger.RememberObjects")
                               : QStringLiteral("param:ImmediateTrigger.RememberDiscarded"));
        }
    }

    reasons.removeDuplicates();
    return reasons;
}

} // namespace

ImmediateExecuteReads immediateExecuteReads(const QString &execute, const QMap<QString, QString> &svars)
{
    const CarriedReads reads = carriedReads(execute.trimmed(), svars, false);
    ImmediateExecuteReads out;
    out.carried = reads.cards || reads.players || reads.cmc || reads.unsupported;
    out.triggerCount = reads.triggerCount;
    return out;
}

void registerImmediateTriggerChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkImmediateTrigger(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkImmediateTrigger;
    registry.add(QStringLiteral("ImmediateTrigger"), check);
}

} // namespace rules
