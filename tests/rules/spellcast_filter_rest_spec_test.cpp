// H2: SpellCast ValidSA and Static triggers (75 and 56 cards): H2: SpellCast ValidSA and Static triggers (75 and 56
// cards) Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

namespace
{
TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

const TriggerEventRule *castRule()
{
    for (const TriggerMode &m : TriggerModeRegistry::instance().modes()) {
        for (const TriggerEventRule &e : m.events) {
            if (e.event == TriggerSpec::Event::SpellCast) {
                return &e;
            }
        }
    }
    return nullptr;
}

TriggerContext spellContext(const char *type, bool singleTarget)
{
    TriggerContext ctx;
    ctx.casterIsController = true;
    ctx.spell.card.typesKnown = true;
    ctx.spell.card.types = {QString::fromLatin1(type)};
    ctx.spell.colorsKnown = true;
    ctx.spell.singleKnown = true;
    ctx.spell.takesOneTarget = singleTarget;
    return ctx;
}
} // namespace

TEST(SpellcastFilterRestSpecTest, TypeBasedValidSaWithSingleTargetParses)
{
    const TriggerSpec s =
        specOf("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Instant.singleTarget,Sorcery.singleTarget | "
               "ValidActivatingPlayer$ You | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    ASSERT_NE(castRule(), nullptr);
    EXPECT_TRUE(castRule()->matches(s, spellContext("Instant", true)));
    EXPECT_TRUE(castRule()->matches(s, spellContext("Sorcery", true)));
    EXPECT_FALSE(castRule()->matches(s, spellContext("Instant", false))) << "no single target";
    EXPECT_FALSE(castRule()->matches(s, spellContext("Creature", true))) << "wrong type";
    TriggerContext unknown = spellContext("Instant", true);
    unknown.spell.singleKnown = false;
    EXPECT_FALSE(castRule()->matches(s, unknown)) << "unknown stays manual";
}

TEST(SpellcastFilterRestSpecTest, SpellDotSingleTargetParses)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card | ValidSA$ Spell.singleTarget | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(castRule()->matches(s, spellContext("Creature", true)));
    EXPECT_FALSE(castRule()->matches(s, spellContext("Creature", false)));
}

TEST(SpellcastFilterRestSpecTest, CastFromExileValidCardParses)
{
    const TriggerSpec s = specOf("Mode$ SpellCast | ValidCard$ Card.wasCastFromExile | Execute$ X");
    EXPECT_EQ(s.unsupported, QStringList{});
    TriggerContext ctx = spellContext("Instant", false);
    ctx.spell.card.castFromKnown = true;
    ctx.spell.card.castFromZone = QStringLiteral("rfg");
    EXPECT_TRUE(castRule()->matches(s, ctx));
    ctx.spell.card.castFromZone = QStringLiteral("hand");
    EXPECT_FALSE(castRule()->matches(s, ctx));
}

TEST(SpellcastFilterRestSpecTest, UnjudgeableValidSaStaysManual)
{
    for (const char *sa : {"Activated", "Spell.Warp"}) {
        const TriggerSpec s = specOf(
            QStringLiteral("Mode$ SpellCast | ValidCard$ Card | ValidSA$ %1 | Execute$ X").arg(QLatin1String(sa)));
        EXPECT_TRUE(s.unsupported.contains(QStringLiteral("trigger-param:SpellCast.ValidSA"))) << sa;
    }
}

TEST(SpellcastFilterRestSpecTest, StaticSpellCastWithARealChainStaysManual)
{
    const QString text =
        QStringLiteral("Name:T\nTypes:Artifact\nT:Mode$ SpellCast | ValidCard$ Card | Static$ True | Execute$ Tr\n"
                       "SVar:Tr:DB$ ChangeZone | Origin$ Command | Destination$ Exile\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("trigger-param:SpellCast.Static")));
}

namespace
{
const TriggerEventRule *landRule()
{
    for (const TriggerMode &m : TriggerModeRegistry::instance().modes()) {
        for (const TriggerEventRule &e : m.events) {
            if (e.event == TriggerSpec::Event::LandPlayed) {
                return &e;
            }
        }
    }
    return nullptr;
}

TriggerContext landContext()
{
    TriggerContext ctx;
    ctx.facts.typesKnown = true;
    ctx.facts.types = {QStringLiteral("Land")};
    return ctx;
}
} // namespace

TEST(SpellcastFilterRestSpecTest, LandPlayedMayPlaySourceParses)
{
    const TriggerSpec s = specOf("Mode$ LandPlayed | ValidCard$ Land | ValidSA$ SpellAbility.MayPlaySource | "
                                 "TriggerZones$ Battlefield | Execute$ X | Secondary$ True");
    EXPECT_EQ(s.unsupported, QStringList{});
    EXPECT_TRUE(s.spellFilter.usesSource());
}

TEST(SpellcastFilterRestSpecTest, LandPlayedOtherValidSaStaysManual)
{
    for (const char *sa : {"SpellAbility", "Spell.MayPlaySource", "SpellAbility.Foo"}) {
        const TriggerSpec s = specOf(
            QStringLiteral("Mode$ LandPlayed | ValidCard$ Land | ValidSA$ %1 | Execute$ X").arg(QLatin1String(sa)));
        EXPECT_TRUE(s.unsupported.contains(QStringLiteral("trigger-param:LandPlayed.ValidSA"))) << sa;
    }
}

TEST(SpellcastFilterRestSpecTest, LandPlayedMayPlaySourceJudgesTheWatchersOwnPermission)
{
    const TriggerSpec s =
        specOf("Mode$ LandPlayed | ValidCard$ Land | ValidSA$ SpellAbility.MayPlaySource | Execute$ X");
    ASSERT_NE(landRule(), nullptr);
    TriggerContext ctx = landContext();
    EXPECT_FALSE(landRule()->matches(s, ctx)) << "Unknown: the server did not say";
    ctx.spell.sourceKnown = true;
    EXPECT_FALSE(landRule()->matches(s, ctx)) << "played from hand, through no permission";
    ctx.spell.throughSource = true;
    EXPECT_TRUE(landRule()->matches(s, ctx));
    const TriggerSpec plain = specOf("Mode$ LandPlayed | ValidCard$ Land | Execute$ X");
    EXPECT_TRUE(landRule()->matches(plain, landContext())) << "a trigger with no ValidSA$ reads nothing of it";
}
