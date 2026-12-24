// t8-642: continuous statics and trigger doubling. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_convert_spec.h>
#include <libcockatrice/rules/panharmonicon_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool allSupported(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    for (const AbilitySupport &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return !s.abilities.isEmpty();
}

bool vetoedByStatic(const char *text)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    return s.vetoedByStatic;
}

const char *kExileCast =
    "Name:Test\nManaCost:2 B\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Permanent.nonLand | "
    "RememberChanged$ True | SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | RememberObjects$ Remembered | StaticAbilities$ MayPlay,ManaConvert | "
    "SubAbility$ DBCleanup | Duration$ Permanent | ForgetOnMoved$ Exile\n"
    "SVar:MayPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered+nonLand | AffectedZone$ Exile\n"
    "SVar:ManaConvert:Mode$ ManaConvert | ValidPlayer$ You | ValidCard$ Card.IsRemembered | "
    "ValidSA$ Spell.MayPlaySource | ManaConversion$ C->AnyColor | AffectedZone$ Exile\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";
} // namespace

TEST(T8642ManaConvert, RememberedSpellConversionIsReadFromTheEffect)
{
    EXPECT_TRUE(allSupported(kExileCast));
}

TEST(T8642ManaConvert, TheLineCoversOnlyARememberedSpell)
{
    const ScriptAbility line = ScriptAbility::parse(
        QStringLiteral("Mode$ ManaConvert | ValidPlayer$ You | ValidCard$ Card.IsRemembered | "
                       "ValidSA$ Spell.MayPlaySource | ManaConversion$ C->AnyColor | AffectedZone$ Exile"));
    const ManaConvertStatic spec = ManaConvertStatic::parse(line);
    ASSERT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.remembered);
    SpendPurpose purpose;
    purpose.kind = SpendPurpose::Spell;
    EXPECT_EQ(spec.covers(purpose, true), Match::No); // not among the Effect's remembered cards
    purpose.rememberedChecked = true;
    EXPECT_EQ(spec.covers(purpose, true), Match::Yes);
    EXPECT_EQ(spec.covers(purpose, false), Match::No); // ValidPlayer$ You
}

TEST(T8642Panharmonicon, AnEffectDoublesTheTriggersOfTheCardItRemembers)
{
    EXPECT_TRUE(
        allSupported("Name:Test\nManaCost:2 U\nTypes:Creature Human\nPT:1/1\n"
                     "A:AB$ Effect | Cost$ 2 T | ValidTgts$ Creature.Other+YouCtrl | StaticAbilities$ STExtraTrigger | "
                     "Duration$ UntilUntaps | RememberObjects$ Targeted | ExileOnMoved$ Battlefield\n"
                     "SVar:STExtraTrigger:Mode$ Panharmonicon | ValidCard$ Card.IsRemembered\n"));
}

TEST(T8642Panharmonicon, TheRememberedWordIsTakenOutOfTheSelector)
{
    const PanharmoniconStatic spec = PanharmoniconStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Panharmonicon | ValidCard$ Card.IsRemembered")));
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.watcherRemembered);
}

TEST(T8642Panharmonicon, APermanentsOwnLineNamingTheRememberedStaysManual)
{
    EXPECT_TRUE(vetoedByStatic("Name:Test\nManaCost:2 U\nTypes:Creature Human\nPT:1/1\n"
                               "S:Mode$ Panharmonicon | ValidCard$ Card.IsRemembered\n"));
}

TEST(T8642ManaConvert, APermanentsOwnLineNamingTheRememberedOrExileStaysManual)
{
    for (const char *line : {"S:Mode$ ManaConvert | ValidCard$ Card.IsRemembered | ManaConversion$ C->AnyColor\n",
                             "S:Mode$ ManaConvert | ValidSA$ Spell.MayPlaySource | ManaConversion$ C->AnyColor\n",
                             "S:Mode$ ManaConvert | ValidSA$ Spell | ManaConversion$ C->AnyColor | "
                             "AffectedZone$ Exile\n"}) {
        const std::string text = std::string("Name:Test\nManaCost:2 U\nTypes:Creature Human\nPT:1/1\n") + line;
        EXPECT_TRUE(vetoedByStatic(text.c_str())) << line;
    }
}

TEST(T8642ManaConvert, TheRememberedWordKeepsTheTraitsAfterIt)
{
    const ManaConvertStatic spec = ManaConvertStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ ManaConvert | ValidCard$ Card.IsRemembered+nonLand | ValidSA$ Spell.MayPlaySource | "
                       "ManaConversion$ C->AnyColor | AffectedZone$ Exile")));
    ASSERT_TRUE(spec.isSupported()) << spec.reasons.join(",").toStdString();
    EXPECT_TRUE(spec.remembered);
    SpendPurpose purpose;
    purpose.kind = SpendPurpose::Spell;
    purpose.rememberedChecked = true;
    purpose.facts.typesKnown = true;
    purpose.facts.types = {QStringLiteral("Land")}; // `Card.nonLand` rejects a land: the trait survived
    EXPECT_EQ(spec.covers(purpose, true), Match::No);
}

TEST(T8642ManaConvert, AnAffectedZoneOtherThanExileStaysManual)
{
    const ManaConvertStatic spec = ManaConvertStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ ManaConvert | ValidCard$ Card.IsRemembered | ValidSA$ Spell.MayPlaySource | "
                       "ManaConversion$ C->AnyColor | AffectedZone$ Graveyard")));
    EXPECT_FALSE(spec.isSupported());
}

TEST(T8642Panharmonicon, TheRememberedWordKeepsTheTraitsAfterIt)
{
    const PanharmoniconStatic spec = PanharmoniconStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Panharmonicon | ValidCard$ Card.IsRemembered+Creature")));
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.watcherRemembered);
}

TEST(T8642Panharmonicon, AConditionalEffectLineStaysManual)
{
    EXPECT_FALSE(
        allSupported("Name:Test\nManaCost:2 U\nTypes:Creature Human\nPT:1/1\n"
                     "A:AB$ Effect | Cost$ 2 T | ValidTgts$ Creature.Other+YouCtrl | StaticAbilities$ STExtraTrigger | "
                     "Duration$ UntilUntaps | RememberObjects$ Targeted | ExileOnMoved$ Battlefield\n"
                     "SVar:STExtraTrigger:Mode$ Panharmonicon | ValidCard$ Card.IsRemembered | "
                     "CheckSVar$ X | SVarCompare$ GE1\nSVar:X:Count$YouCtrl\n"));
}
