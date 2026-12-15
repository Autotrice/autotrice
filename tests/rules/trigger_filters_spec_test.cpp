// F2: SpellCast ValidSA and trigger Static, IsPresent, CheckSVar.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const char *params)
{
    return TriggerSpec::parse(ScriptAbility::parse(QString::fromLatin1(params)));
}

QStringList reasonsOf(const char *trigger, const char *svars = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Bear\nPT:1/1\nT:") +
                         QString::fromLatin1(trigger) + QLatin1Char('\n') + QString::fromLatin1(svars);
    const CardFace face = CardScript::parse(text).faces[0];
    return face.triggers.isEmpty() ? QStringList{QStringLiteral("(no trigger)")}
                                   : checkTriggerLine(face, face.triggers[0]);
}

bool castMatches(const TriggerSpec &spec, const QStringList &types)
{
    const TriggerEventRule *rule = nullptr;
    for (const TriggerMode &m : TriggerModeRegistry::instance().modes()) {
        for (const TriggerEventRule &e : m.events) {
            if (e.event == TriggerSpec::Event::SpellCast) {
                rule = &e;
            }
        }
    }
    if (!rule) {
        ADD_FAILURE() << "no SpellCast rule";
        return false;
    }
    TriggerContext ctx;
    ctx.casterIsController = true;
    ctx.spell.card.typesKnown = true;
    ctx.spell.card.types = types;
    ctx.spell.colorsKnown = true;
    return rule->matches(spec, ctx);
}
} // namespace

TEST(TriggerFiltersSpecTest, SpellCastValidSaSpellIsSupported)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.hasSpellAbilityFilter);
    EXPECT_TRUE(castMatches(s, {"Instant"}));
}

TEST(TriggerFiltersSpecTest, SpellCastValidSaPropsFilterTheSpell)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.Creature | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(castMatches(s, {"Creature"}));
    EXPECT_FALSE(castMatches(s, {"Instant"}));
    const TriggerSpec alt = specOf("Mode$ SpellCast | ValidSA$ Spell.Creature,Spell.Instant | Execute$ X");
    EXPECT_EQ(alt.unsupported, QStringList{});
    EXPECT_TRUE(castMatches(alt, {"Instant"}));
    EXPECT_FALSE(castMatches(alt, {"Land"}));
}

TEST(TriggerFiltersSpecTest, SpellCastValidSaOtherFormsStayManual)
{
    const QStringList reason{"trigger-param:SpellCast.ValidSA"};
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidSA$ Activated | Execute$ X").unsupported, reason);
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidSA$ SpellAbility.Chosen | Execute$ X").unsupported, reason);
    EXPECT_EQ(specOf("Mode$ SpellCast | ValidSA$ Spell.EquippedBy | Execute$ X").unsupported, reason);
    EXPECT_FALSE(specOf("Mode$ SpellCast | ValidSA$ Activated | Execute$ X").supported());
}

TEST(TriggerFiltersSpecTest, StaticTrueIsReadCentrallyAndNeverOffered)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.staticCleanup);
    EXPECT_FALSE(s.matches(TriggerSpec::Event::SpellCast));
    const TriggerSpec phase = specOf("Mode$ Phase | Phase$ Upkeep | Static$ True | Execute$ X");
    EXPECT_TRUE(phase.staticCleanup);
    EXPECT_FALSE(phase.matches(TriggerSpec::Event::Phase));
}

TEST(TriggerFiltersSpecTest, StaticOtherThanTrueStaysManual)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | Static$ False | Execute$ X");
    EXPECT_FALSE(s.staticCleanup);
    EXPECT_EQ(s.unsupported, (QStringList{"trigger-param:SpellCast.Static"}));
}

TEST(TriggerFiltersSpecTest, StaticTriggerChainOtherThanCleanupKeepsItsReason)
{
    const QStringList cleanup = reasonsOf("Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ Clr",
                                          "SVar:Clr:DB$ Cleanup | ClearRemembered$ True\n");
    EXPECT_EQ(cleanup, QStringList{});
    const QStringList draw =
        reasonsOf("Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ Dr", "SVar:Dr:DB$ Draw | NumCards$ 1\n");
    EXPECT_TRUE(draw.contains(QStringLiteral("trigger-param:SpellCast.Static")));
}

TEST(TriggerFiltersSpecTest, IsPresentAndCheckSVarGateEveryModeCentrally)
{
    for (const char *mode : {"Mode$ SpellCast | ValidCard$ Card", "Mode$ Phase | Phase$ Upkeep",
                             "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self",
                             "Mode$ Attacks | ValidCard$ Creature.YouCtrl"}) {
        const QString base = QString::fromLatin1(mode);
        const TriggerSpec present = TriggerSpec::parse(
            ScriptAbility::parse(base + QStringLiteral(" | IsPresent$ Creature.YouCtrl | Execute$ X")));
        EXPECT_EQ(present.unsupported, QStringList{}) << mode;
        EXPECT_TRUE(present.gate.conditional) << mode;
        const TriggerSpec check = TriggerSpec::parse(ScriptAbility::parse(
            base + QStringLiteral(" | CheckSVar$ Count$Valid Land.YouCtrl | SVarCompare$ GE3 | Execute$ X")));
        EXPECT_EQ(check.unsupported, QStringList{}) << mode;
        EXPECT_TRUE(check.gate.conditional) << mode;
    }
}

TEST(TriggerFiltersSpecTest, AbilityCastValidSaNamedFormsAreSupportedOthersManual)
{
    EXPECT_EQ(specOf("Mode$ AbilityCast | ValidSA$ Activated.Loyalty | ValidCard$ Card | Execute$ X").unsupported,
              QStringList{});
    EXPECT_EQ(specOf("Mode$ AbilityCast | ValidSA$ Activated.Foo | ValidCard$ Card | Execute$ X").unsupported,
              (QStringList{"trigger-param:AbilityCast.ValidSA"}));
}
