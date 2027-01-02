// #4405: the ImmediateTrigger link of a replacement body is read by one shared check, with the Moved, enter and
// DamageDone contexts passing only what they seed and can carry. This table pins each key by every context. Made-up
// scripts only.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
const char *kMovedLine =
    "Event$ Moved | ActiveZones$ Battlefield | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
    "ReplaceWith$ Exile";
const char *kEnterLine = "Event$ Moved | ValidCard$ Card.Self+escaped | Destination$ Battlefield | ReplaceWith$ Body | "
                         "ReplacementResult$ Updated";
const char *kDamageLine =
    "Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ You | ReplaceWith$ Body | PreventionEffect$ True";

const QString triggerLine(const QString &params)
{
    return QStringLiteral("DB$ ImmediateTrigger | Execute$ Go") +
           (params.isEmpty() ? QString() : QStringLiteral(" | ") + params);
}

CardFace faceWith(const QString &line, const QString &trigger)
{
    CardFace face;
    face.name = "Immediate Trigger Context";
    face.types = "Creature Snake";
    face.pt = "1/1";
    face.replacements.append(ScriptAbility::parse(line));
    face.svars.insert(QStringLiteral("Go"), QStringLiteral("DB$ Draw | Defined$ You | NumCards$ 1"));
    face.svars.insert(QStringLiteral("X"), QStringLiteral("Number$2"));
    face.svars.insert(QStringLiteral("NumTimes"), QStringLiteral("Count$xPaid"));
    if (line == QLatin1String(kMovedLine)) {
        face.svars.insert(QStringLiteral("Exile"),
                          QStringLiteral("DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard | "
                                         "SubAbility$ Trigger"));
        face.svars.insert(QStringLiteral("Trigger"), triggerLine(trigger));
    } else if (line == QLatin1String(kEnterLine)) {
        face.svars.insert(QStringLiteral("Body"),
                          QStringLiteral("DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ "
                                         "2 | SubAbility$ Trigger"));
        face.svars.insert(QStringLiteral("Trigger"), triggerLine(trigger));
    } else {
        face.svars.insert(QStringLiteral("Body"), triggerLine(trigger));
    }
    return face;
}

/// Whether the Moved follow-up accepts an ImmediateTrigger with @p params.
bool movedAccepts(const QString &params)
{
    const CardFace face = faceWith(QString::fromLatin1(kMovedLine), params);
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements.first());
    return spec.kind == ReplacementSpec::MoveBodyLine && spec.moveBody().supported();
}

/// Whether the enter-with-counters follow-up accepts it.
bool enterAccepts(const QString &params)
{
    const CardFace face = faceWith(QString::fromLatin1(kEnterLine), params);
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements.first());
    return (spec.kind == ReplacementSpec::SelfEntersWithCounters ||
            spec.kind == ReplacementSpec::RememberedEntersWithCounters) &&
           spec.isApplied();
}

/// Whether the DamageDone chain accepts it.
bool damageAccepts(const QString &params)
{
    const CardFace face = faceWith(QString::fromLatin1(kDamageLine), params);
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements.first());
    return spec.kind == ReplacementSpec::DamageBodyLine && spec.isApplied();
}
} // namespace

TEST(ImmediateTriggerContextTable, KeysByReplacementContext)
{
    struct Row
    {
        const char *key;
        const char *params;
        bool moved;
        bool enter;
        bool damage;
    };
    const QList<Row> rows = {
        {"ConditionDefined", "ConditionDefined$ Self | ConditionPresent$ Creature", true, true, true},
        {"ConditionPresent", "ConditionPresent$ Creature", true, true, true},
        {"ConditionCompare", "ConditionPresent$ Creature | ConditionCompare$ GE1", true, true, true},
        {"ConditionZone", "ConditionPresent$ Creature.YouOwn | ConditionZone$ Battlefield | ConditionCompare$ GE2",
         true, true, true},
        {"RememberObjects", "RememberObjects$ Remembered", true, true, true},
        {"RememberEach", "RememberObjects$ Remembered | RememberEach$ True", true, false, true},
        {"TriggerAmount", "TriggerAmount$ Remembered$Amount", true, false, true},
        {"RememberSVarAmount", "RememberSVarAmount$ X", true, false, true},
        {"Announce", "Announce$ NumTimes | AnnounceMax$ 3 | ConditionCheckSVar$ NumTimes", false, false, false},
    };
    for (const Row &row : rows) {
        const QString params = QString::fromLatin1(row.params);
        EXPECT_EQ(movedAccepts(params), row.moved) << row.key << " (Moved)";
        EXPECT_EQ(enterAccepts(params), row.enter) << row.key << " (enter)";
        EXPECT_EQ(damageAccepts(params), row.damage) << row.key << " (DamageDone)";
    }
}

// The DamageDone context has the replaced damage amount; Moved and enter have none.
TEST(ImmediateTriggerContextTable, DamageDoneAmountsKeepTheReplacedDamage)
{
    for (const QString &params : {QStringLiteral("TriggerAmount$ ReplaceCount$DamageAmount"),
                                  QStringLiteral("TriggerAmount$ ReplaceCount$DamageAmount/Twice"),
                                  QStringLiteral("RememberSVarAmount$ ReplaceCount$DamageAmount")}) {
        EXPECT_TRUE(damageAccepts(params)) << params.toStdString();
        EXPECT_FALSE(movedAccepts(params)) << params.toStdString();
        EXPECT_FALSE(enterAccepts(params)) << params.toStdString();
    }
    EXPECT_FALSE(damageAccepts(QStringLiteral("TriggerAmount$ ReplaceCount$DamageAmount/Bogus")));
    EXPECT_FALSE(damageAccepts(QStringLiteral("RememberSVarAmount$ Unknown")));
}

// The shared check still refuses forms none of the contexts can read.
TEST(ImmediateTriggerContextTable, UnreadableConditionsStayRefusedInEveryContext)
{
    const QString bad = QStringLiteral("ConditionDefined$ Self | ConditionPresent$ Creature | ConditionCompare$ Bogus");
    EXPECT_FALSE(movedAccepts(bad));
    EXPECT_FALSE(enterAccepts(bad));
    EXPECT_FALSE(damageAccepts(bad));
}
