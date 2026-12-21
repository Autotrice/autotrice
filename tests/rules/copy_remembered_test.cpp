// Defined$ Remembered (CopyPermanent): one token copy of each card an earlier link remembered.

#include <gtest/gtest.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CopySpec parseLine(const QString &abilityText)
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(abilityText), {}, spec)) << abilityText.toStdString();
    return spec;
}

QStringList reasonsOf(const QString &copyLink)
{
    const CardFace face = CardScript::parse("Name:Remember Copier\n"
                                            "ManaCost:1 B\n"
                                            "Types:Creature Human\n"
                                            "PT:2/2\n"
                                            "A:AB$ ChangeZone | Cost$ T | Origin$ Graveyard | Destination$ Exile | "
                                            "ValidTgts$ Creature | RememberChanged$ True | SubAbility$ DBCopy\n"
                                            "SVar:DBCopy:" +
                                            copyLink + "\n")
                              .faces.value(0);
    QStringList reasons;
    for (const AbilitySupport &a : checkSupport(face).abilities) {
        reasons += a.reasons;
    }
    return reasons;
}
} // namespace

TEST(CopyRemembered, ParsesSupported)
{
    const CopySpec s = parseLine("DB$ CopyPermanent | Defined$ Remembered | AddTypes$ Spirit | AtEOT$ Exile");
    EXPECT_EQ(s.defined, "Remembered");
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
}

TEST(CopyRemembered, ControllerIsTheRememberedCardsControllerOrYou)
{
    EXPECT_TRUE(parseLine("DB$ CopyPermanent | Defined$ Remembered | Controller$ You").isSupported());
    // One token per remembered card can copy a different controller's card, so Controller$ there is only `You`.
    EXPECT_FALSE(parseLine("DB$ CopyPermanent | Defined$ Remembered | Controller$ RememberedController").isSupported());
    // A controller the handler can't resolve stays manual.
    EXPECT_FALSE(parseLine("DB$ CopyPermanent | Defined$ Remembered | Controller$ Remembered").isSupported());
}

TEST(CopyRemembered, ChainWithProducerStands)
{
    const QStringList reasons = reasonsOf("DB$ CopyPermanent | Defined$ Remembered");
    for (const QString &r : reasons) {
        EXPECT_FALSE(r.contains("CopyPermanent")) << r.toStdString();
    }
}

TEST(CopyRemembered, UnsupportedModifiersStayManual)
{
    EXPECT_FALSE(parseLine("DB$ CopyPermanent | Defined$ Remembered | SetColor$ ChosenColor").isSupported());
    // RememberTokens$ with nothing after it that reads the tokens is read (copy_exceptions_test.cpp has the chains).
    EXPECT_TRUE(parseLine("DB$ CopyPermanent | Defined$ Remembered | RememberTokens$ True").isSupported());
}
