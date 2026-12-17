// ImmediateTrigger: the support side. The resolve side is game/effects/immediate_trigger_handler.cpp in the network
// library. When its optional Remembered condition holds, it puts a reflexive trigger token on the controller's stack
// that resolves Execute$ on its own (letting the controller choose targets after the first half of the ability ran).

#include "../effect_registry.h"
#include "../link_condition.h"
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

/// Whether the Execute$ chain, or any SVar it names, reads the objects RememberObjects$ would carry into it
/// (`Remembered`, `TriggerRemembered$`, `IsTriggerRemembered`, `DelayTrigger...`). A `Cleanup` link only forgets.
/// With @p allowCmc, the reads `TriggerRemembered$CardManaCost|CardPower|CardToughness|Amount` are not counted: the
/// reflexive trigger carries the remembered cards themselves for them (RememberObjects$ Remembered|RememberedCard).
/// With @p allowPlain, a bare `Remembered` word (`Defined$ Remembered`) is not counted either: the reflexive trigger
/// carries the remembered cards themselves (RememberObjects$ Remembered|RememberedCard), read through Defined$.
bool readsCarriedObjects(const QString &execute,
                         const QMap<QString, QString> &svars,
                         bool allowCmc = false,
                         bool allowPlain = false)
{
    static const QRegularExpression notWord(QStringLiteral("[^A-Za-z0-9_]+"));
    static const QRegularExpression plainRemembered(QStringLiteral("\\bRemembered\\b"));
    QStringList queue{execute};
    QSet<QString> seen{execute};
    while (!queue.isEmpty()) {
        QString text = svars.value(queue.takeFirst());
        if (allowCmc) {
            text.remove(QLatin1String("TriggerRemembered$CardManaCost"));
            // The carried cards' own facts (their summed power or toughness, how many there are) ride along too.
            text.remove(QLatin1String("TriggerRemembered$CardPower"));
            text.remove(QLatin1String("TriggerRemembered$CardToughness"));
            text.remove(QLatin1String("TriggerRemembered$Amount"));
        }
        if (allowPlain) {
            text.remove(plainRemembered);
        }
        if (ScriptAbility::parse(text).api != QLatin1String("Cleanup") &&
            (text.contains(QLatin1String("Remember")) || text.contains(QLatin1String("DelayTrigger")))) {
            return true;
        }
        for (const QString &word : text.split(notWord, Qt::SkipEmptyParts)) {
            if (svars.contains(word) && !seen.contains(word)) {
                seen.insert(word);
                queue.append(word);
            }
        }
    }
    return false;
}

/// DR2j: the RememberObjects$ values other than the remembered cards that the server carries into the reflexive
/// trigger.
bool carriesNamedObjects(const QString &rem)
{
    return rem == QLatin1String("Targeted") || rem == QLatin1String("ParentTarget") ||
           rem == QLatin1String("TriggeredAttacker") || rem == QLatin1String("TriggeredAttackerLKICopy");
}

QStringList checkImmediateTrigger(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Execute", "ConditionDefined", "ConditionPresent", "ConditionCompare",
                                          "RememberObjects"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);

    const QString execute = ability.param(QStringLiteral("Execute")).trimmed();
    if (execute.isEmpty()) {
        reasons.append(QStringLiteral("param:ImmediateTrigger.Execute"));
    } else if (svars && !svars->contains(execute)) {
        reasons.append(QStringLiteral("svar-missing:") + execute);
    }

    const bool hasCondDef = ability.has(QStringLiteral("ConditionDefined"));
    const bool hasCondPres = ability.has(QStringLiteral("ConditionPresent"));
    const bool hasCondCmp = ability.has(QStringLiteral("ConditionCompare"));
    if (hasCondDef || hasCondPres || hasCondCmp) {
        const QString defined = ability.param(QStringLiteral("ConditionDefined")).trimmed();
        // F3-11: RememberedLKI reads the same cards, when the selector reads nothing a departed card loses.
        const bool lki = defined == QLatin1String("RememberedLKI") &&
                         LinkGate::lkiSelectorReadable(ability.param(QStringLiteral("ConditionPresent")).trimmed());
        if (defined != QLatin1String("Remembered") && !lki) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.ConditionDefined"));
        }
        const QString present = ability.param(QStringLiteral("ConditionPresent")).trimmed();
        const ValidSelector sel = ValidSelector::parse(present);
        if (present.isEmpty() || !sel.isSupported()) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.ConditionPresent"));
        }
        if (hasCondCmp && !validLiteralCompare(ability.param(QStringLiteral("ConditionCompare")))) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.ConditionCompare"));
        }
    }

    if (ability.has(QStringLiteral("RememberObjects"))) {
        const QString rem = ability.param(QStringLiteral("RememberObjects")).trimmed();
        // TriggeredCardLKICopy carries the spell's mana value. Any other value is accepted only when the chain never
        // reads what would be carried, or when the server carries the named objects itself (DR2j): the remembered
        // cards (Remembered, RememberedCard, RememberedLKI), the parent link's target (Targeted, ParentTarget) and the
        // attacker that set the trigger off (TriggeredAttacker, TriggeredAttackerLKICopy). Each is read back as
        // `Remembered` / `TriggerRemembered$` in the chain.
        // Remembered forms carry the remembered cards' mana value only with a condition on Remembered.
        const bool rememberedForm = rem == QLatin1String("Remembered") || rem == QLatin1String("RememberedCard") ||
                                    rem == QLatin1String("RememberedLKI");
        const bool carriesObjects = rememberedForm || carriesNamedObjects(rem);
        const bool carriesCmc = rememberedForm ? hasCondDef : carriesObjects;
        if (rem != QLatin1String("TriggeredCardLKICopy") &&
            (!svars || readsCarriedObjects(execute, *svars, carriesCmc, carriesObjects))) {
            reasons.append(QStringLiteral("param:ImmediateTrigger.RememberObjects"));
        }
    }

    reasons.removeDuplicates();
    return reasons;
}

} // namespace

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
