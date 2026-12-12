// Mode$ RolledDie: a player rolled a die (a resolved RollDice link; a coin flip is not a die). ValidPlayer$ is who
// rolled; ValidResult$ narrows the number rolled ("4", "1,2", "GE4", "LE3", "EQ6", "GT4", "LT3"); Natural$ True is
// accepted because the server rolls no modifiers, so every result is natural. ValidSides$, "Highest", ValidSA$ and
// RolledToVisitAttractions$ are not tracked, so a trigger that reads them stays manual. Mode$ RolledDieOnce stays
// manual.

#include "../trigger_mode.h"
#include "event_params.h"

namespace rules
{

namespace
{

bool parseResultTest(const QString &text, TriggerSpec::RollTest &out)
{
    QString rest = text.trimmed();
    TriggerSpec::RollTest::Op op = TriggerSpec::RollTest::Op::Eq;
    for (const auto &[prefix, which] : {std::pair{"GE", TriggerSpec::RollTest::Op::Ge},
                                        std::pair{"LE", TriggerSpec::RollTest::Op::Le},
                                        std::pair{"GT", TriggerSpec::RollTest::Op::Gt},
                                        std::pair{"LT", TriggerSpec::RollTest::Op::Lt},
                                        std::pair{"EQ", TriggerSpec::RollTest::Op::Eq}}) {
        if (rest.startsWith(QLatin1String(prefix))) {
            op = which;
            rest = rest.mid(2);
            break;
        }
    }
    bool ok = false;
    const int value = rest.toInt(&ok);
    if (!ok || value < 1) {
        return false;
    }
    out.op = op;
    out.value = value;
    return true;
}

void parseRolledDie(const ScriptAbility &trigger, TriggerSpec &spec)
{
    spec.event = TriggerSpec::Event::RolledDie;
    eventparams::checkParams(trigger, spec, QStringLiteral("RolledDie"),
                             {"ValidPlayer", "ValidResult", "Natural", "Execute", "TriggerZones", "OptionalDecider"});
    if (!eventparams::playerFilter(trigger.param(QStringLiteral("ValidPlayer")), spec.player)) {
        spec.unsupported.append(QStringLiteral("trigger-param:RolledDie.ValidPlayer"));
    }
    const QString natural = trigger.param(QStringLiteral("Natural")).trimmed();
    if (!natural.isEmpty() && natural != QLatin1String("True")) {
        spec.unsupported.append(QStringLiteral("trigger-param:RolledDie.Natural"));
    }
    const QString results = trigger.param(QStringLiteral("ValidResult")).trimmed();
    if (!results.isEmpty()) {
        for (const QString &part : results.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            TriggerSpec::RollTest test;
            if (!parseResultTest(part, test)) {
                spec.rolledResults.clear();
                spec.unsupported.append(QStringLiteral("trigger-param:RolledDie.ValidResult"));
                return;
            }
            spec.rolledResults.append(test);
        }
    }
}

bool rolledDieMatches(const TriggerSpec &spec, const TriggerContext &context)
{
    if (spec.player != TriggerSpec::PlayerFilter::Any &&
        (spec.player == TriggerSpec::PlayerFilter::You) != context.subjectIsController) {
        return false;
    }
    if (spec.rolledResults.isEmpty()) {
        return true;
    }
    if (context.rolledResult < 1) {
        return false; // unset (-1) result must not satisfy LE/LT filters
    }
    for (const TriggerSpec::RollTest &test : spec.rolledResults) {
        const int n = context.rolledResult;
        switch (test.op) {
            case TriggerSpec::RollTest::Op::Eq:
                if (n == test.value) {
                    return true;
                }
                break;
            case TriggerSpec::RollTest::Op::Ge:
                if (n >= test.value) {
                    return true;
                }
                break;
            case TriggerSpec::RollTest::Op::Le:
                if (n <= test.value) {
                    return true;
                }
                break;
            case TriggerSpec::RollTest::Op::Gt:
                if (n > test.value) {
                    return true;
                }
                break;
            case TriggerSpec::RollTest::Op::Lt:
                if (n < test.value) {
                    return true;
                }
                break;
        }
    }
    return false;
}

} // namespace

void registerRolledDieTrigger(TriggerModeRegistry &registry)
{
    TriggerMode mode;
    mode.name = QStringLiteral("RolledDie");
    mode.apis = {QStringLiteral("RolledDie")};
    mode.parse = parseRolledDie;
    mode.checksChain = true;
    TriggerEventRule rule;
    rule.event = TriggerSpec::Event::RolledDie;
    rule.matches = rolledDieMatches;
    rule.subjectIsPlayer = true;
    rule.defaultText = QStringLiteral("When a player rolls a die.");
    mode.events.append(rule);
    registry.add(mode);
}

} // namespace rules
