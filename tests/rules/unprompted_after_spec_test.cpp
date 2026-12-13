// F1-4: a pick that asks nobody ("sacrifice this", "discard your hand", "discard N at random") may follow an earlier
// effect; any pick where a player chooses stays manual. Fixtures are made-up scripts in Forge's syntax.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &spell, const QString &sub)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(spell));
    face.svars.insert("B", sub);
    return checkSupport(face).abilities[0].reasons;
}

const QString kToken = QStringLiteral("SP$ Token | TokenScript$ w_1_1_soldier | SubAbility$ B");
const QString kFetch = QStringLiteral("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Card | "
                                      "Hidden$ True | SubAbility$ B");
} // namespace

TEST(UnpromptedAfter, SacrificeSelfAfterTokenIsAccepted)
{
    EXPECT_TRUE(reasonsOf(kToken, "DB$ Sacrifice").isEmpty());
    EXPECT_TRUE(reasonsOf(kToken, "DB$ Sacrifice | SacValid$ Self").isEmpty());
    EXPECT_TRUE(reasonsOf(kToken, "DB$ Sacrifice | SacValid$ Card.Self | Amount$ 1").isEmpty());
}

TEST(UnpromptedAfter, DiscardHandAndRandomAfterFetchAreAccepted)
{
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ Hand").isEmpty());
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ Random | NumCards$ 2").isEmpty());
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ Player.Opponent | Mode$ Random").isEmpty());
}

TEST(UnpromptedAfter, ChosenPicksStayRefused)
{
    EXPECT_EQ(reasonsOf(kToken, "DB$ Sacrifice | SacValid$ Creature"), QStringList{"prompt:after-token"});
    EXPECT_EQ(reasonsOf(kToken, "DB$ Sacrifice | SacValid$ Self | Optional$ True"), QStringList{"prompt:after-token"});
    EXPECT_EQ(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ TgtChoose"), QStringList{"prompt:after-changezone"});
    EXPECT_TRUE(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ Random | NumCards$ X")
                    .contains("prompt:after-changezone"));
    EXPECT_EQ(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ Random | DiscardValid$ Land"),
              QStringList{"prompt:after-changezone"});
    EXPECT_EQ(reasonsOf(kFetch, "DB$ Discard | Defined$ You | Mode$ Hand | RememberDiscarded$ True"),
              QStringList{"prompt:after-changezone"});
}

TEST(UnpromptedAfter, SecondPickAfterAPickStaysRefused)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Discard | Defined$ You | Mode$ Hand | SubAbility$ B"));
    face.svars.insert("B", "DB$ Discard | Defined$ Player.Opponent | Mode$ TgtChoose");
    EXPECT_EQ(checkSupport(face).abilities[0].reasons, QStringList{"prompt:after-discard"});
}
