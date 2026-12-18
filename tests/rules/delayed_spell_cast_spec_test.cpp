// DELAYED-SPELL-CAST: DelayedTriggerSpec accepts a delayed `Mode$ SpellCast` trigger whose trigger line and Execute
// chain the engine reads, and names a reason for the forms it does not. Made-up lines in Forge's script syntax.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>

using namespace rules;

namespace
{
const QMap<QString, QString> kSvars = {
    {"Ok", "DB$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | "
           "ThisTurn$ True | Execute$ Copy"},
    {"AnySpell", "DB$ DelayedTrigger | Mode$ SpellCast | ValidActivatingPlayer$ You | Execute$ Copy"},
    {"Cmc", "DB$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Instant.cmcLE4,Sorcery.cmcLE4 | "
            "ValidActivatingPlayer$ You | ThisTurn$ True | Execute$ Copy"},
    {"Static", "DB$ DelayedTrigger | Mode$ SpellCast | ValidActivatingPlayer$ You | Static$ True | Execute$ Copy"},
    {"BadFilter", "DB$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Instant.Bogus | ValidActivatingPlayer$ You | "
                  "Execute$ Copy"},
    {"BadWho", "DB$ DelayedTrigger | Mode$ SpellCast | ValidActivatingPlayer$ Player.Bogus | Execute$ Copy"},
    {"BadExec", "DB$ DelayedTrigger | Mode$ SpellCast | ValidActivatingPlayer$ You | Execute$ Nope"},
    {"Lki", "DB$ DelayedTrigger | Mode$ SpellCast | ValidActivatingPlayer$ You | Execute$ Copy | "
            "RememberObjects$ TriggeredNewCardLKICopy"},
    {"Copy", "DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True"},
    {"Nope", "DB$ Bogus | Defined$ TriggeredSpellAbility"},
};

DelayedTriggerSpec parse(const char *name)
{
    return DelayedTriggerSpec::parse(ScriptAbility::parse(kSvars.value(name)), kSvars);
}
} // namespace

TEST(DelayedSpellCastSpec, ReadableFormsAreSupported)
{
    for (const char *name : {"Ok", "AnySpell", "Cmc"}) {
        const DelayedTriggerSpec spec = parse(name);
        EXPECT_TRUE(spec.supported()) << name << ": " << spec.reasons.join(",").toStdString();
        EXPECT_EQ(spec.svar, QString(name));
    }
    EXPECT_TRUE(parse("Ok").thisTurn);
    EXPECT_FALSE(parse("AnySpell").thisTurn);
}

TEST(DelayedSpellCastSpec, UnreadFormsStayManualWithAReason)
{
    EXPECT_FALSE(parse("Static").supported());
    EXPECT_TRUE(parse("Static").reasons.contains("trigger-param:SpellCast.Static"));
    EXPECT_FALSE(parse("BadFilter").supported());
    EXPECT_FALSE(parse("BadWho").supported());
    EXPECT_FALSE(parse("BadExec").supported());
    EXPECT_TRUE(parse("Lki").reasons.contains("delayed:RememberObjects.TriggeredNewCardLKICopy.SpellCast"));
    EXPECT_FALSE(parse("Ok").reasons.contains("delayed:mode.SpellCast"));
}
