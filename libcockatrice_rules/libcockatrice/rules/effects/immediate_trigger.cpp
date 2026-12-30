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

/// The `ReplaceCount$DamageAmount` forms a DamageDone body binds to the damage it replaces.
bool damageAmountForm(const QString &text)
{
    static const QString prefix = QStringLiteral("ReplaceCount$DamageAmount");
    if (!text.startsWith(prefix)) {
        return false;
    }
    static const QRegularExpression form(
        QStringLiteral("^/(Twice|Thrice|HalfUp|HalfDown|Minus\\.[1-9]\\d*|Plus\\.[1-9]\\d*)$"));
    const QString suffix = text.mid(prefix.size());
    return suffix.isEmpty() || form.match(suffix).hasMatch();
}

/// The one amount reader for an ImmediateTrigger's TriggerAmount$/RememberSVarAmount$: the ordinary amount evaluator,
/// plus the replaced damage a DamageDone body binds (`ReplaceCount$DamageAmount` and its forms) when @p replacedDamage.
bool immediateTriggerAmountOk(const QString &raw, const QMap<QString, QString> *svars, bool replacedDamage)
{
    const QString text = raw.trimmed();
    if (text.isEmpty()) {
        return false;
    }
    if (replacedDamage) {
        QString resolved = text;
        for (int depth = 0;
             svars && depth < 4 && !resolved.startsWith(QLatin1String("ReplaceCount$")) && svars->contains(resolved);
             ++depth) {
            resolved = svars->value(resolved).trimmed();
        }
        if (resolved.startsWith(QLatin1String("ReplaceCount$DamageAmount"))) {
            return damageAmountForm(resolved);
        }
        bool literal = false;
        const int n = resolved.toInt(&literal);
        if (literal) {
            return n >= 1; // a DamageDone body reads a positive replaced amount or Remembered number
        }
        return svars && CountExpr::parseAmount(text, *svars).isSupported();
    }
    if (!svars) {
        return true;
    }
    bool literal = false;
    const int n = text.toInt(&literal);
    if (literal) {
        return n >= 1;
    }
    return CountExpr::parseAmount(text, *svars).isSupported();
}

ImmediateTriggerCheck checkImmediateTriggerInContextImpl(const ScriptAbility &ability,
                                                         bool playerChosen,
                                                         const QMap<QString, QString> *svars,
                                                         const ImmediateTriggerContext &context)
{
    ImmediateTriggerCheck out;
    QStringList contextReasons;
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
    const bool announceRead = context.announces && !announced.isEmpty() && svars &&
                              svars->value(announced).trimmed() == QLatin1String("Count$xPaid");
    if (announceRead) {
        for (const char *key : {"Announce", "AnnounceMax"}) {
            keys.insert(QString::fromLatin1(key));
        }
        if (ability.param(QStringLiteral("ConditionCheckSVar")).trimmed() == announced &&
            !ability.has(QStringLiteral("ConditionSVarCompare"))) {
            keys.insert(QStringLiteral("ConditionCheckSVar")); // the default gate is "one or more times"
        }
    }
    if (!context.announces) {
        for (const char *key : {"Announce", "AnnounceMax"}) {
            if (ability.has(QString::fromLatin1(key))) {
                contextReasons.append(QStringLiteral("param:ImmediateTrigger.") + QLatin1String(key));
            }
        }
    }
    if (!context.carriesDiscarded && ability.has(QStringLiteral("RememberDiscarded"))) {
        contextReasons.append(QStringLiteral("param:ImmediateTrigger.RememberDiscarded"));
    }
    if (!context.remembersEach && ability.has(QStringLiteral("RememberEach"))) {
        contextReasons.append(QStringLiteral("param:ImmediateTrigger.RememberEach"));
    }
    if (!context.carriesNumber) {
        for (const char *key : {"TriggerAmount", "RememberSVarAmount"}) {
            if (ability.has(QString::fromLatin1(key))) {
                contextReasons.append(QStringLiteral("param:ImmediateTrigger.") + QLatin1String(key));
            }
        }
    }
    if (context.onlySeededRememberObjects && ability.has(QStringLiteral("RememberObjects"))) {
        const QString remember = ability.param(QStringLiteral("RememberObjects")).trimmed();
        if (!remember.isEmpty() && remember != QLatin1String("Remembered") &&
            remember != QLatin1String("RememberedCard")) {
            contextReasons.append(QStringLiteral("param:ImmediateTrigger.RememberObjects"));
        }
    }
    if (context.guardedGate) {
        const QString defined = ability.param(QStringLiteral("ConditionDefined")).trimmed();
        const QString present = ability.param(QStringLiteral("ConditionPresent")).trimmed();
        const QString compare = ability.param(QStringLiteral("ConditionCompare")).trimmed();
        bool gate = ability.api == QLatin1String("ImmediateTrigger") &&
                    context.remembered == ImmediateTriggerContext::Remembered::GuardedStep &&
                    defined == QLatin1String("Remembered") && present == QLatin1String("Card") &&
                    (!ability.has(QStringLiteral("ConditionCompare")) || compare == QLatin1String("GE1"));
        static const QSet<QString> conditionKeys = {"ConditionDefined", "ConditionPresent", "ConditionCompare"};
        static const QSet<QString> refused = {"IsPresent",          "PresentDefined",   "PresentCompare",
                                              "PresentZone",        "RememberEach",     "TriggerAmount",
                                              "RememberSVarAmount", "RememberDiscarded"};
        for (const auto &pair : ability.params) {
            if ((pair.first.startsWith(QLatin1String("Condition")) && !conditionKeys.contains(pair.first)) ||
                refused.contains(pair.first)) {
                gate = false;
            }
        }
        for (const QString &raw :
             ability.param(QStringLiteral("RememberObjects")).split(QLatin1Char('&'), Qt::SkipEmptyParts)) {
            const QString form = raw.trimmed();
            if (form != QLatin1String("Remembered") && form != QLatin1String("RememberedCard") &&
                form != QLatin1String("RememberedLKI")) {
                gate = false;
            }
        }
        if (!gate) {
            contextReasons.append(QStringLiteral("param:ImmediateTrigger.ConditionDefined"));
        }
        const QString execute = ability.param(QStringLiteral("Execute")).trimmed();
        if (execute.isEmpty() || !svars || immediateExecuteReadsRemembered(execute, svars)) {
            contextReasons.append(QStringLiteral("param:ImmediateTrigger.Remembered"));
        }
    }
    if (context.executeNeedsCarriedObjects) {
        const QString execute = ability.param(QStringLiteral("Execute")).trimmed();
        if (svars && !execute.isEmpty()) {
            const ImmediateExecuteReads reads = immediateExecuteReads(execute, *svars);
            if (reads.triggerCount) {
                contextReasons.append(QStringLiteral("param:ImmediateTrigger.TriggerCount"));
            }
            const QString remember = ability.param(QStringLiteral("RememberObjects")).trimmed();
            if (remember.isEmpty() && reads.carried) {
                contextReasons.append(QStringLiteral("param:ImmediateTrigger.Remembered"));
            }
        }
    }
    QStringList &reasons = out.reasons;
    reasons = checkLinkParams(ability, keys, playerChosen);

    if (ability.has(QStringLiteral("RememberSVarAmount")) && context.carriesNumber) {
        // REMEMBER-SVAR: the number an SVar holds is carried into the reflexive trigger as its RememberedNumber
        // (`Count$TriggerRememberAmount`). Only an amount the server can work out is read, and one number at a time.
        const QString name = ability.param(QStringLiteral("RememberSVarAmount")).trimmed();
        bool literal = false;
        name.toInt(&literal);
        const bool nameOk =
            !name.isEmpty() && (literal ? (!context.replacedDamage || name.toInt() >= 1)
                                        : (svars && immediateTriggerAmountOk(name, svars, context.replacedDamage)));
        if (!nameOk) {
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

    if (ability.has(QStringLiteral("TriggerAmount")) && context.carriesNumber) {
        // The amount rides on the reflexive trigger's event and is read there from this resolve's remembered
        // values (Remembered$Amount, Count$RememberedNumber, /DivideEvenlyDown.N, or the replaced damage). Only an
        // expression the amount evaluator can work out is automated.
        const QString amount = ability.param(QStringLiteral("TriggerAmount")).trimmed();
        if (amount.isEmpty() || !immediateTriggerAmountOk(amount, svars, context.replacedDamage)) {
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
            const ImmediateExecuteReads reads = immediateExecuteReads(execute, *svars, carried.players);
            unread = reads.unsupported || (reads.cards && !(carried.allCarried && carried.cards)) ||
                     (reads.players && !(carried.allCarried && carried.players)) || (reads.cmc && !carriesCmc);
        }
        if ((rem != QLatin1String("TriggeredCardLKICopy") || carriesDiscarded) && unread) {
            reasons.append(ability.has(QStringLiteral("RememberObjects"))
                               ? QStringLiteral("param:ImmediateTrigger.RememberObjects")
                               : QStringLiteral("param:ImmediateTrigger.RememberDiscarded"));
        }
    }

    reasons.append(contextReasons);
    reasons.removeDuplicates();
    out.reasons = reasons;
    out.contextReasons = contextReasons;
    out.contextReasons.removeDuplicates();
    return out;
}

} // namespace

ImmediateTriggerCheck checkImmediateTriggerInContext(const ScriptAbility &ability,
                                                     bool playerChosen,
                                                     const QMap<QString, QString> *svars,
                                                     const ImmediateTriggerContext &context)
{
    return checkImmediateTriggerInContextImpl(ability, playerChosen, svars, context);
}

/// Shared predicate: what the Execute$ chain of a reflexive trigger (through @p svars, following the SVar names it
/// mentions) reads of the objects RememberObjects$ carries. A `Cleanup` link only forgets.
ImmediateExecuteReads immediateExecuteReads(const QString &execute,
                                            const QMap<QString, QString> &svars,
                                            bool carriedPlayers,
                                            bool strictUnknown)
{
    static const QRegularExpression notWord(QStringLiteral("[^A-Za-z0-9_]+"));
    static const QRegularExpression plainRemembered(QStringLiteral("\\bRemembered\\b"));
    ImmediateExecuteReads out;
    const QString start = execute.trimmed();
    QStringList queue{start};
    QSet<QString> seen{start};
    while (!queue.isEmpty()) {
        const QString name = queue.takeFirst();
        if (!svars.contains(name)) {
            if (strictUnknown && !name.isEmpty()) {
                out.unknown = true;
            }
            continue;
        }
        const QString text = svars.value(name);
        const ScriptAbility parsed = ScriptAbility::parse(text);
        if (strictUnknown) {
            if (!text.trimmed().isEmpty() && !parsed.isValid()) {
                out.unknown = true;
            }
            for (const char *key : {"SubAbility", "Execute"}) {
                const QString next = parsed.param(QString::fromLatin1(key)).trimmed();
                if (!next.isEmpty() && !svars.contains(next)) {
                    out.unknown = true;
                }
            }
        }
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
                    out.delayTrigger = true;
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
        const auto follow = [&](const QString &name) {
            if (svars.contains(name) && !seen.contains(name)) {
                seen.insert(name);
                queue.append(name);
            }
        };
        for (const QString &word : text.split(notWord, Qt::SkipEmptyParts)) {
            follow(word);
        }
        // A selector's stat test (`cmcLEX`, `cmcLEFoo`) names its SVar only inside the word, so follow the variable
        // the selector names (`xVar`) as well.
        const auto followSelector = [&](const QString &candidate) {
            const ValidSelector selector = ValidSelector::parse(candidate, true, true, false, true);
            if (selector.usesX() && !selector.xVar.isEmpty()) {
                if (strictUnknown && !svars.contains(selector.xVar)) {
                    out.unknown = true;
                }
                follow(selector.xVar);
            }
        };
        followSelector(parsed.api);
        for (const auto &param : parsed.params) {
            followSelector(param.second);
        }
    }
    out.carried = out.cards || out.players || out.cmc || out.unsupported || out.delayTrigger;
    return out;
}

bool immediateExecuteReadsRemembered(const QString &execute, const QMap<QString, QString> *svars)
{
    const QString name = execute.trimmed();
    if (name.isEmpty()) {
        return false;
    }
    if (!svars || !svars->contains(name)) {
        return true; // an unreadable chain is refused, never bound
    }
    const ImmediateExecuteReads reads = immediateExecuteReads(name, *svars, false, true);
    return reads.unknown || reads.carried;
}

void registerImmediateTriggerChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkImmediateTriggerInContext(ability, playerChosen, nullptr, immediateTriggerDefaultContext()).reasons;
    };
    check.checkWithSvars = [](const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars) {
        return checkImmediateTriggerInContext(ability, playerChosen, svars, immediateTriggerDefaultContext()).reasons;
    };
    registry.add(QStringLiteral("ImmediateTrigger"), check);
}

} // namespace rules
