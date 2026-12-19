// Repeat: the support side. The resolve side is effectsupport::repeatPasses (game/effects/repeat_expand.cpp in
// the network library), which the resolver's expand step calls.
//
// "Do this N times" (`DB$ Repeat | RepeatSubAbility$ DBX | MaxRepeat$ N`): the RepeatSubAbility$ chain runs N times
// in a row, N worked out once when the spell resolves (a literal, X paid, or a Count$ the server computes). The
// stop forms (RepeatCheckSVar$, RepeatPresent$, RepeatDefined$) are measured at plan time (RP1): the resolver plans
// one pass, measures the stop condition against the planned state, and plans another pass or stops. They are
// supported when the condition can be read there. RepeatOptional$ stays manual. A Repeat link's own ValidTgts$ is
// picked once, before the first pass, as a TargetOnly link; the passes read it as Targeted.

#include "../card_script.h"
#include "../count_expr.h"
#include "../effect_registry.h"
#include "../link_facts.h"
#include "../static_condition.h"

namespace rules
{

namespace
{

/// The most links one pass of the repeated chain may have.
constexpr int kMaxRepeatChain = 8;

QString lineOf(const ScriptAbility &link, const QString &next)
{
    QString line = link.kind + QStringLiteral("$ ") + link.api;
    for (const auto &pair : link.params) {
        if (pair.first != QLatin1String("SubAbility")) {
            line += QStringLiteral(" | ") + pair.first + QStringLiteral("$ ") + pair.second;
        }
    }
    if (!next.isEmpty()) {
        line += QStringLiteral(" | SubAbility$ ") + next;
    }
    return line;
}

/// The TargetOnly link that stands in for the Repeat's own targets, ahead of the first pass.
QString targetLineOf(const ScriptAbility &repeat, const QString &next)
{
    QString line = QStringLiteral("DB$ TargetOnly");
    for (const char *key : {"ValidTgts", "TargetMin", "TargetMax", "TgtPrompt"}) {
        if (repeat.has(QString::fromLatin1(key))) {
            line += QStringLiteral(" | ") + QString::fromLatin1(key) + QStringLiteral("$ ") +
                    repeat.param(QString::fromLatin1(key));
        }
    }
    return line + QStringLiteral(" | SubAbility$ ") + next;
}

/// The ways one stop condition reads the board at plan time.
enum class CheckShape
{
    Value, ///< an integer, or an SVar a pass link writes (StoreSVar)
    Set,   ///< the planned Remembered/Imprinted set
    Live,  ///< a live count of a fact no pass link writes
    Refused,
};

bool plainInt(const QString &text)
{
    bool ok = false;
    text.trimmed().toInt(&ok);
    return ok;
}

/// A pass link whose stop-condition read can't be modelled by planned splicing: the pass is spliced raw, so anything
/// that needs an answer, a roll or its own loop is left to RP2.
bool splicedPassBlocker(const ScriptAbility &link)
{
    static const QSet<QString> rolls = {"RollDice", "FlipCoin", "Clash", "GenericChoice", "RepeatEach", "Repeat"};
    if (rolls.contains(link.api)) {
        return true;
    }
    if (link.has(QStringLiteral("Optional")) || link.has(QStringLiteral("UnlessCost")) ||
        link.has(QStringLiteral("UnlessPayer")) || link.has(QStringLiteral("UnlessSwitched"))) {
        return true;
    }
    return false;
}

/// Planned remembered producers: which Remember/Imprint keys a pass link may use, by API.
bool producerKnown(const ScriptAbility &link, QString &badKey)
{
    static const QHash<QString, QStringList> producers = {
        {"Dig", {"RememberChanged", "Imprint", "ForgetOtherRemembered"}},
        {"DigMultiple", {"RememberChanged", "Imprint", "ForgetOtherRemembered"}},
        {"Mill", {"RememberMilled"}},
        {"ChangeZone", {"RememberChanged", "ForgetOtherRemembered", "RememberTargets", "RememberLKI"}},
        {"ChangeZoneAll", {"RememberChanged"}},
        {"DigUntil", {"RememberFound", "ImprintFound"}},
        {"Cleanup", {"ClearRemembered", "ClearImprinted"}},
    };
    static const QStringList keys = {"RememberChanged", "Imprint",        "RememberMilled",        "RememberFound",
                                     "ImprintFound",    "Remember",       "ForgetOtherRemembered", "RememberTargets",
                                     "RememberLKI",     "RememberPlayers"};
    for (const QString &key : keys) {
        if (link.has(key) && link.param(key).trimmed() != QLatin1String("False") &&
            !producers.value(link.api).contains(key)) {
            badKey = key;
            return false;
        }
    }
    return true;
}

/// What the pass writes, as the facts table sees it.
linkfacts::Writes passWrites(const QList<ScriptAbility> &pass)
{
    linkfacts::Writes writes;
    for (const ScriptAbility &link : pass) {
        writes.add(link);
    }
    return writes;
}

/// @p text without its literal math suffixes (`/HalfUp`, `/Plus.2`, ...): the count underneath is what decides which
/// facts the value reads.
QString withoutMathSuffix(const QString &text)
{
    static const QRegularExpression suffix(
        QStringLiteral("/(?:Twice|Thrice|HalfUp|HalfDown|(?:Plus|Minus|Times|LimitMax|LimitMin|DivideEvenlyUp|"
                       "DivideEvenlyDown)\\.\\d+)$"));
    QString base = text.trimmed();
    for (QRegularExpressionMatch m = suffix.match(base); m.hasMatch(); m = suffix.match(base)) {
        base.chop(m.capturedLength());
    }
    return base;
}

/// Classifies one SVar operand or body. @p storeNames: SVar names a pass link writes with StoreSVar$.
CheckShape
classifyBody(const QString &body, const QSet<QString> &storeNames, const linkfacts::Writes &writes, QString &why)
{
    const QString text = body.trimmed();
    if (plainInt(text)) {
        return CheckShape::Value;
    }
    static const QRegularExpression literalNumber(QStringLiteral("^Number\\$-?\\d+$"));
    if (literalNumber.match(text).hasMatch()) {
        return CheckShape::Value; // Forge's wrapper for a literal, as a Count$ reads it
    }
    static const QRegularExpression chainSet(QStringLiteral("[Rr]emembered|[Ii]mprinted"));
    if (chainSet.match(text).hasMatch()) {
        static const QRegularExpression zoneSet(QStringLiteral("^Count\\$Valid\\w* .*Is(Remembered|Imprinted)"));
        if (zoneSet.match(text).hasMatch()) {
            why = QStringLiteral("zone-set"); // counted in a zone the cards haven't reached while the pass is planned
            return CheckShape::Refused;
        }
        if (text.contains(QLatin1Char('/')) && !text.contains(QStringLiteral("/Plus.")) &&
            !text.contains(QStringLiteral("/Minus."))) {
            why = QStringLiteral("set-math");
            return CheckShape::Refused;
        }
        // only the enumerated forms read the planned set; any other mention (a selector that compares against
        // Remembered, a different Count$ shape) is not modelled
        static const QRegularExpression setForm(
            QStringLiteral("^Remembered\\$(Valid\\s+[^\\s]*|Amount|DifferentCardNames)(/(Plus|Minus)\\.\\d+)?$"));
        QString selector = text;
        if (selector.startsWith(QLatin1String("Remembered$Valid"))) {
            selector = selector.mid(int(QStringLiteral("Remembered$Valid").size()));
        } else {
            selector.clear();
        }
        if (!setForm.match(text).hasMatch() || chainSet.match(selector).hasMatch()) {
            why = QStringLiteral("set-shape");
            return CheckShape::Refused;
        }
        return CheckShape::Set;
    }
    linkfacts::Reads reads;
    // Q8a: a literal math suffix doesn't change what the count under it reads.
    if (!linkfacts::svarReads(text, reads) && !linkfacts::svarReads(withoutMathSuffix(text), reads)) {
        why = QStringLiteral("unreadable");
        return CheckShape::Refused;
    }
    if (linkfacts::conflicts(reads, writes)) {
        why = QStringLiteral("after-pass");
        return CheckShape::Refused;
    }
    return CheckShape::Live;
}

/// Checks the stop condition; adds reasons. Returns whether a stop param was given.
bool checkStop(const ScriptAbility &repeat,
               const QMap<QString, QString> &svars,
               const QList<ScriptAbility> &pass,
               QStringList &reasons)
{
    const QString svarKey = repeat.param(QStringLiteral("RepeatCheckSVar")).trimmed();
    const QString defined = repeat.param(QStringLiteral("RepeatDefined")).trimmed();
    const QString present = repeat.param(QStringLiteral("RepeatPresent")).trimmed();
    const bool hasStop = !svarKey.isEmpty() || !defined.isEmpty() || !present.isEmpty();
    if (!hasStop) {
        if (repeat.has(QStringLiteral("RepeatCompare")) || repeat.has(QStringLiteral("RepeatSVarCompare"))) {
            reasons << QStringLiteral("repeat:check:compare-only");
        }
        return false;
    }
    QSet<QString> storeNames;
    for (const ScriptAbility &link : pass) {
        if (link.has(QStringLiteral("StoreSVar"))) {
            storeNames.insert(link.param(QStringLiteral("StoreSVar")).trimmed());
        }
    }
    const linkfacts::Writes writes = passWrites(pass);
    auto refuse = [&](const QString &shape) { reasons << QStringLiteral("repeat:check:") + shape; };
    for (const ScriptAbility &link : pass) {
        if (splicedPassBlocker(link)) {
            reasons << QStringLiteral("repeat:until.spliced-pass");
            break;
        }
    }
    bool setCheck = false;
    if (!svarKey.isEmpty() && (!defined.isEmpty() || !present.isEmpty())) {
        refuse(QStringLiteral("both")); // the SVar check and a RepeatDefined$/RepeatPresent$ check are not combined
    } else if (!svarKey.isEmpty()) {
        QString why;
        CheckShape shape = CheckShape::Value;
        if (storeNames.contains(svarKey) && !svars.contains(svarKey)) {
            shape = CheckShape::Value;
        } else if (!svars.contains(svarKey)) {
            shape = CheckShape::Refused;
            why = QStringLiteral("missing");
        } else {
            shape = classifyBody(svars.value(svarKey), storeNames, writes, why);
        }
        if (shape == CheckShape::Refused) {
            refuse(why);
        }
        setCheck = shape == CheckShape::Set;
    } else {
        if (!defined.isEmpty() && defined != QLatin1String("Remembered") && defined != QLatin1String("Imprinted")) {
            refuse(QStringLiteral("defined"));
        } else if (!defined.isEmpty()) {
            setCheck = true;
        } else {
            // RepeatPresent alone counts the battlefield
            linkfacts::Reads reads;
            if (!linkfacts::svarReads(QStringLiteral("Count$Valid ") + present, reads)) {
                refuse(QStringLiteral("unreadable"));
            } else if (linkfacts::conflicts(reads, writes)) {
                refuse(QStringLiteral("after-pass"));
            }
        }
        if (defined.isEmpty() == false && present.isEmpty()) {
            refuse(QStringLiteral("present-missing"));
        }
    }
    // the compare: RepeatCompare$ for RepeatDefined/RepeatPresent, RepeatSVarCompare$ otherwise; default GE1
    const QString compareKey = (svarKey.isEmpty() && repeat.has(QStringLiteral("RepeatCompare")))
                                   ? QStringLiteral("RepeatCompare")
                                   : QStringLiteral("RepeatSVarCompare");
    const QString compare = repeat.has(compareKey) ? repeat.param(compareKey).trimmed() : QStringLiteral("GE1");
    ConditionCompare parsed;
    if (!ConditionCompare::parse(compare, parsed)) {
        refuse(QStringLiteral("compare"));
    } else if (!parsed.operandSVar.isEmpty()) {
        QString why;
        const CheckShape shape = classifyBody(svars.value(parsed.operandSVar), storeNames, writes, why);
        if (shape == CheckShape::Refused || shape == CheckShape::Set) {
            refuse(QStringLiteral("operand"));
        }
    }
    if (setCheck) {
        // the counted cards must be visible: a card the pass leaves face down in the library or hand can't be filtered
        for (const ScriptAbility &link : pass) {
            QString badKey;
            if (!producerKnown(link, badKey)) {
                reasons << QStringLiteral("repeat:Repeat.remembered-from:%1.%2").arg(link.api, badKey);
                continue;
            }
            const QString to = link.has(QStringLiteral("DestinationZone"))
                                   ? link.param(QStringLiteral("DestinationZone"))
                                   : link.param(QStringLiteral("Destination"));
            const bool remembers = link.has(QStringLiteral("RememberChanged")) || link.has(QStringLiteral("Imprint")) ||
                                   link.has(QStringLiteral("RememberMilled"));
            if (remembers && (to == QLatin1String("Hand") || to == QLatin1String("Library")) &&
                link.param(QStringLiteral("Reveal")).trimmed() != QLatin1String("True")) {
                reasons << QStringLiteral("repeat:check-hidden");
            }
        }
    }
    return true;
}

QStringList checkRepeat(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static thread_local int nesting = 0;
    if (!svars) {
        return {QStringLiteral("param:Repeat.svars")};
    }
    static const QSet<QString> allowed = {"RepeatSubAbility", "MaxRepeat", "Mandatory", "ValidTgts", "TargetMin",
                                          "TargetMax", "TgtPrompt", "RepeatCheckSVar", "RepeatSVarCompare",
                                          "RepeatDefined", "RepeatPresent", "RepeatCompare",
                                          // the plan loop's marker carries its pass count (RP1)
                                          "__RepeatPass", "__RepeatLinks"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const QString head = ability.param(QStringLiteral("RepeatSubAbility")).trimmed();
    QList<ScriptAbility> pass;
    for (QString key = head; !key.isEmpty() && pass.size() <= kMaxRepeatChain;) {
        const ScriptAbility link = ScriptAbility::parse(svars->value(key));
        if (!link.isValid()) {
            reasons << QStringLiteral("param:Repeat.RepeatSubAbility:unparsed");
            break;
        }
        pass.append(link);
        key = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    const QString max = ability.param(QStringLiteral("MaxRepeat")).trimmed();
    const bool stopParam = ability.has(QStringLiteral("RepeatCheckSVar")) ||
                           ability.has(QStringLiteral("RepeatDefined")) || ability.has(QStringLiteral("RepeatPresent"));
    if (max.isEmpty()) {
        if (!stopParam) {
            reasons << QStringLiteral("param:Repeat.MaxRepeat:missing");
        }
    } else if (bool literal = false; max.toInt(&literal) < 0 || !literal) { // parseAmount leaves integers to callers
        const CountExpr count = CountExpr::parseAmount(max, *svars);
        if (!count.isSupported() || count.usesTarget() || count.usesParentTarget() || count.usesTriggeredCard() ||
            count.usesTriggeredSpell() || count.usesTriggerLifeAmount() || count.usesTriggerDamageAmount() ||
            count.usesTriggerAmount() || count.usesTriggerRememberedCmc() || count.usesTriggerStormCount()) {
            reasons << QStringLiteral("expr:Repeat.MaxRepeat");
        }
    }
    if (reasons.isEmpty() || !pass.isEmpty()) {
        checkStop(ability, *svars, pass, reasons);
    }
    if (head.isEmpty()) {
        reasons << QStringLiteral("param:Repeat.RepeatSubAbility:missing");
    } else if (pass.size() > kMaxRepeatChain) {
        reasons << QStringLiteral("repeat:chain-too-long");
    }
    if (!reasons.isEmpty() || nesting > 2) {
        if (nesting > 2) {
            reasons << QStringLiteral("repeat:nested");
        }
        reasons.removeDuplicates();
        return reasons;
    }
    // Two passes back to back, checked as one chain: a later pass's picks are asked when the spell is planned, before
    // the earlier pass has run, so the ordinary "pick after an effect that changes it" rules apply across passes.
    CardFace twice;
    twice.svars = *svars;
    QStringList keys;
    if (ability.has(QStringLiteral("ValidTgts"))) {
        // the Repeat's own targets are picked once, before the first pass (effectsupport::repeatPasses)
        keys << QStringLiteral("__RepeatTargets");
    }
    for (int round = 0; round < 2; ++round) {
        for (int i = 0; i < pass.size(); ++i) {
            keys << QStringLiteral("__Repeat%1_%2").arg(round).arg(i);
        }
    }
    const int lead = ability.has(QStringLiteral("ValidTgts")) ? 1 : 0;
    if (lead) {
        twice.svars.insert(keys.first(), targetLineOf(ability, QStringLiteral("__Repeat0_0")));
    }
    for (int i = lead; i < keys.size(); ++i) {
        const ScriptAbility &link = pass[(i - lead) % pass.size()];
        if (link.has(QStringLiteral("ValidTgts"))) {
            reasons << QStringLiteral("repeat:%1.ValidTgts").arg(link.api); // one arrow set per link, not per pass
        }
        twice.svars.insert(keys[i], lineOf(link, i + 1 < keys.size() ? keys[i + 1] : QString()));
    }
    ++nesting;
    reasons.append(checkAbilityChain(twice, ScriptAbility::parse(twice.svars.value(keys.first()))));
    --nesting;
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerRepeatChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        Q_UNUSED(ability)
        Q_UNUSED(playerChosen)
        return QStringList{QStringLiteral("param:Repeat.svars")};
    };
    check.checkWithSvars = checkRepeat;
    check.changesBoard = true;
    check.changesHand = true;
    registry.add(QStringLiteral("Repeat"), check);
}

} // namespace rules
