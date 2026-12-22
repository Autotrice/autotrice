/** @file effect_triggered_card_remember_test.cpp
 *  @brief An Effect whose one-off SpellCast trigger chains a second Effect that remembers the cast spell
 *  (`RememberObjects$ TriggeredCard`) and puts counters on it as it enters. Made-up card.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
const char *kBoonCard = R"(Name:Test Summoner
ManaCost:1 G
Types:Creature Human
PT:1/1
A:AB$ Mana | Cost$ T | Produced$ Any | SubAbility$ DBEffectAddCounter
SVar:DBEffectAddCounter:DB$ Effect | Triggers$ SpellCast
SVar:SpellCast:Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You | TriggerZones$ Command | OneOff$ True | Execute$ ReplEff
SVar:ReplEff:DB$ Effect | ReplacementEffects$ ETBAddCounter | RememberObjects$ TriggeredCard
SVar:ETBAddCounter:Event$ Moved | Origin$ Stack | Destination$ Battlefield | ValidCard$ Card.IsRemembered | ReplaceWith$ ETBAddExtra | ReplacementResult$ Updated
SVar:ETBAddExtra:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ 2 | SubAbility$ DBRemoveSelf
SVar:DBRemoveSelf:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile
Oracle:x
)";

QString reasons(const FaceSupport &s)
{
    QStringList all;
    for (const AbilitySupport &a : s.abilities) {
        all << a.reasons;
    }
    return all.join(", ");
}

EffectStaticSpec parse(const QString &line, const QMap<QString, QString> &svars)
{
    return EffectStaticSpec::parse(ScriptAbility::parse(line), svars);
}
} // namespace

TEST(EffectTriggeredCardRemember, OneOffSpellCastBoonFaceIsSupported)
{
    const CardFace face = CardScript::parse(QString::fromLatin1(kBoonCard)).faces[0];
    const FaceSupport s = checkSupport(face);
    ASSERT_FALSE(s.abilities.isEmpty());
    for (const AbilitySupport &a : s.abilities) {
        EXPECT_TRUE(a.supported) << a.reasons.join(", ").toStdString();
    }
    EXPECT_FALSE(reasons(s).contains(QLatin1String("OneOff"))) << reasons(s).toStdString();
    EXPECT_FALSE(reasons(s).contains(QLatin1String("TriggeredCard"))) << reasons(s).toStdString();
}

TEST(EffectTriggeredCardRemember, ChainReadsTheOneOffTrigger)
{
    const CardFace face = CardScript::parse(QString::fromLatin1(kBoonCard)).faces[0];
    const EffectStaticSpec outer = parse(face.svars.value("DBEffectAddCounter"), face.svars);
    EXPECT_TRUE(outer.supported()) << outer.reasons.join(", ").toStdString();
    EXPECT_EQ(outer.oneOffTriggers, QStringList{"SpellCast"});
    EXPECT_EQ(outer.triggers, QStringList{"SpellCast"});

    const EffectStaticSpec inner = parse(face.svars.value("ReplEff"), face.svars);
    EXPECT_TRUE(inner.supported()) << inner.reasons.join(", ").toStdString();
    EXPECT_TRUE(inner.remembersTriggered);
    EXPECT_EQ(inner.replacements, QStringList{"ETBAddCounter"});
}

TEST(EffectTriggeredCardRemember, OneOffStaysManualOutsideAnEffectTrigger)
{
    // A granted or printed trigger keeps the key and its trigger-param reason.
    const ScriptAbility granted = effectTriggerLine(
        QStringLiteral("Mode$ SpellCast | ValidCard$ Creature | OneOff$ True | Execute$ X"));
    EXPECT_TRUE(granted.has(QStringLiteral("OneOff")));
    const ScriptAbility inEffect = effectTriggerLine(
        QStringLiteral("Mode$ SpellCast | ValidCard$ Creature | OneOff$ True | Execute$ X"), true);
    EXPECT_FALSE(inEffect.has(QStringLiteral("OneOff")));
    EXPECT_TRUE(effectTriggerOneOff(QStringLiteral("Mode$ SpellCast | OneOff$ True | Execute$ X")));
    EXPECT_FALSE(effectTriggerOneOff(QStringLiteral("Mode$ SpellCast | Execute$ X")));
}

TEST(EffectTriggeredCardRemember, TriggeredCardOutsideSpellCastChainIsRefused)
{
    const char *text = R"(Name:Test Spell
ManaCost:G
Types:Instant
A:SP$ Effect | ReplacementEffects$ ETBAddCounter | RememberObjects$ TriggeredCard
SVar:ETBAddCounter:Event$ Moved | Origin$ Stack | Destination$ Battlefield | ValidCard$ Card.IsRemembered | ReplaceWith$ ETBAddExtra | ReplacementResult$ Updated
SVar:ETBAddExtra:DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ 2
Oracle:x
)";
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("param:Effect.RememberObjects.TriggeredCard")))
        << reasons(s).toStdString();
}

TEST(EffectTriggeredCardRemember, OneOffWithSeveralTriggersSpendsOnlyThatTrigger)
{
    const QMap<QString, QString> svars{
        {"A", "Mode$ SpellCast | ValidCard$ Creature | OneOff$ True | Execute$ X"},
        {"B", "Mode$ SpellCast | ValidCard$ Land | Execute$ X"},
        {"X", "DB$ Draw"},
    };
    const EffectStaticSpec spec = parse(QStringLiteral("DB$ Effect | Triggers$ A,B"), svars);
    EXPECT_TRUE(spec.supported()) << spec.reasons.join(", ").toStdString();
    EXPECT_EQ(spec.oneOffTriggers, QStringList{"A"});
    EXPECT_EQ(spec.triggers, (QStringList{"A", "B"}));
}
