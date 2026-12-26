// T8-071: a Discard or Sacrifice pick that follows another effect resumes the rest of the chain.
// The pick's options are worked out when the step is reached (the server replans the rest of the chain after the
// answer), so the support check must not refuse it just because an earlier link changed the hand or board.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &spell, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(spell));
    for (auto it = svars.cbegin(); it != svars.cend(); ++it) {
        face.svars.insert(it.key(), it.value());
    }
    return checkSupport(face).abilities[0].reasons;
}
} // namespace

// Joo Dee, One of Many: Surveil, copy this creature, then sacrifice an artifact or creature. CopyPermanent runs
// straight through, so the Sacrifice after it may pause and ask on the live board.
TEST(T8071ResumeAfterPrompt, CopyPermanentThenSacrificeResumes)
{
    const QStringList reasons = reasonsOf("SP$ Surveil | Amount$ 1 | SubAbility$ DBCopy",
                                          {{"DBCopy", "DB$ CopyPermanent | Defined$ Self | SubAbility$ DBSac"},
                                           {"DBSac", "DB$ Sacrifice | Defined$ You | SacValid$ Artifact,Creature"}});
    EXPECT_FALSE(reasons.contains(QStringLiteral("prompt:after-copypermanent"))) << reasons.join(' ').toStdString();
}

// Speedbrood Stalker: a secret choose, then a sacrifice of their choice, then the chosen permanent. ChooseCard runs
// straight through (its chosen cards are part of the saved pause state), so the sacrifices after it may pause.
TEST(T8071ResumeAfterPrompt, ChooseCardThenSacrificeResumes)
{
    const QStringList reasons = reasonsOf(
        "SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBChoose",
        {{"DBChoose", "DB$ ChooseCard | Defined$ You | Choices$ Creature,Planeswalker | Mandatory$ True | "
                      "SubAbility$ DBSac1"},
         {"DBSac1", "DB$ Sacrifice | Defined$ Targeted | SacValid$ Creature,Planeswalker | SubAbility$ DBSac2"},
         {"DBSac2", "DB$ Sacrifice | Defined$ Targeted | SacValid$ Permanent.ChosenCard"}});
    EXPECT_FALSE(reasons.contains(QStringLiteral("prompt:after-sacrifice"))) << reasons.join(' ').toStdString();
}

// A pick inside a mode of a Charm that opens the chain is asked too: the server's pausableChain follows the chain
// through the chosen modes (#3421).
TEST(T8071ResumeAfterPrompt, PickInsideAModeOfAnOpeningCharmResumes)
{
    const QStringList reasons = reasonsOf("SP$ Charm | CharmNum$ 1 | Choices$ T",
                                          {{"T", "DB$ Token | TokenAmount$ 1 | TokenScript$ w_1_1 | SubAbility$ S"},
                                           {"S", "DB$ Sacrifice | SacValid$ Creature"}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(' ').toStdString();
}
