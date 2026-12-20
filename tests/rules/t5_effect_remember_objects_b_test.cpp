// t5a-effect-remember-objects-b: `ForgetOnCast$ <selector> | Duration$ Permanent` is the same "next spell you cast"
// effect as the form without a Duration (Permanent is the life it has until its spell binds), so it is supported.
// Any other Duration, a remembered set or a target still keeps the binding manual. Scripts are made-up cards.

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *effect, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(effect) +
                         QLatin1Char('\n') +
                         QStringLiteral("SVar:Cheaper:Mode$ ReduceCost | ValidCard$ Card | Activator$ You | Type$ "
                                        "Spell | Amount$ 1\n") +
                         QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(T5EffectRememberObjectsBTest, ForgetOnCastWithPermanentDurationIsSupported)
{
    EXPECT_TRUE(supported("Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.nonCreature+YouCtrl"));
    EXPECT_TRUE(
        supported("Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.nonCreature+YouCtrl | Duration$ Permanent"));
}

TEST(T5EffectRememberObjectsBTest, ForgetOnCastWithAnotherDurationStaysManual)
{
    EXPECT_FALSE(
        supported("Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.YouCtrl | Duration$ UntilYourNextTurn"));
    EXPECT_FALSE(
        supported("Effect | StaticAbilities$ Cheaper | ForgetOnCast$ Card.YouCtrl | RememberObjects$ Targeted"));
}
