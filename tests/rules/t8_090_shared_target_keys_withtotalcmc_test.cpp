// Shared target key `WithTotalCMC$`: the summed mana value bound on a picked set of cards.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const QString &body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + body;
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const QString &body)
{
    const FaceSupport s = supportOf(body);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

QStringList reasonsOf(const QString &body)
{
    const FaceSupport s = supportOf(body);
    return s.abilities.isEmpty() ? QStringList() : s.abilities[0].reasons;
}
} // namespace

TEST(T8_090WithTotalCmc, ChangeZonePicksReadLiteralAndComputedLimits)
{
    EXPECT_TRUE(supported(QStringLiteral(
        "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeNum$ 2 | WithTotalCMC$ 4 | "
        "Hidden$ True | ChangeType$ Creature.YouOwn\n")));
    EXPECT_TRUE(supported(QStringLiteral(
        "A:SP$ ChangeZone | Origin$ Library | Destination$ Battlefield | ChangeNum$ X | WithTotalCMC$ 6 | "
        "ChangeType$ Creature.YouCtrl\nSVar:X:Count$ValidLibrary Creature.YouCtrl\n")));
    EXPECT_TRUE(supported(QStringLiteral(
        "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeNum$ X | WithTotalCMC$ Y | "
        "Hidden$ True | ChangeType$ Creature.YouOwn\nSVar:X:Count$ValidGraveyard Creature.YouOwn\n"
        "SVar:Y:Count$ValidGraveyard Creature.YouOwn\n")))
        << reasonsOf(
               QStringLiteral(
                   "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ChangeNum$ X | WithTotalCMC$ Y | "
                   "Hidden$ True | ChangeType$ Creature.YouOwn\nSVar:X:Count$ValidGraveyard Creature.YouOwn\n"
                   "SVar:Y:Count$ValidGraveyard Creature.YouOwn\n"))
               .join(", ")
               .toStdString();
}

TEST(T8_090WithTotalCmc, DigReadsLiteralAndComputedLimits)
{
    EXPECT_TRUE(supported(QStringLiteral(
        "A:SP$ Dig | DigNum$ 7 | WithTotalCMC$ 4 | ChangeNum$ Any | ChangeValid$ Card.Permanent+nonLand | "
        "DestinationZone$ Battlefield | DestinationZone2$ Library | RestRandomOrder$ True\n")));
    EXPECT_TRUE(supported(QStringLiteral(
        "A:SP$ Dig | DigNum$ 8 | ChangeNum$ 2 | Optional$ True | ChangeValid$ Creature | WithTotalCMC$ 6 | "
        "DestinationZone$ Battlefield | RestRandomOrder$ True\n")));
    EXPECT_TRUE(supported(QStringLiteral(
        "A:AB$ Dig | Cost$ 1 T | DigNum$ 8 | ChangeNum$ 2 | ChangeValid$ Artifact | WithTotalCMC$ X | Optional$ True | "
        "DestinationZone$ Battlefield | DestinationZone2$ Library | RestRandomOrder$ True\n"
        "SVar:X:Sacrificed$CardManaCost\n")));
}

TEST(T8_090WithTotalCmc, PlayReadsLiteralAndComputedLimits)
{
    EXPECT_TRUE(supported(QStringLiteral(
        "A:SP$ Play | Valid$ Card.YouOwn | ValidSA$ Instant,Sorcery | WithTotalCMC$ 6 | ValidZone$ Graveyard | "
        "Amount$ 2 | WithoutManaCost$ True | Optional$ True\n")));
    EXPECT_TRUE(
        supported(QStringLiteral("A:SP$ Play | Valid$ Card.nonLand+YouOwn | ValidZone$ Exile | Amount$ All | "
                                 "WithoutManaCost$ True | ValidSA$ Spell | Optional$ True | WithTotalCMC$ 10\n")));
    const QString rodPlay = QStringLiteral(
        "A:AB$ Play | Cost$ X T | Defined$ ExiledWith | ValidSA$ Spell | Amount$ All | WithTotalCMC$ X | "
        "WithoutManaCost$ True | Optional$ True\nSVar:X:Count$xPaid\n");
    EXPECT_TRUE(supported(rodPlay)) << reasonsOf(rodPlay).join(", ").toStdString();
}

TEST(T8_090WithTotalCmc, UnreadableOrMisfitFormsStayManual)
{
    QStringList why =
        reasonsOf(QStringLiteral("A:SP$ Dig | DigNum$ 7 | WithTotalCMC$ Foo | ChangeNum$ Any | ChangeValid$ Card\n"));
    EXPECT_TRUE(why.contains(QStringLiteral("param:Dig.WithTotalCMC"))) << why.join(", ").toStdString();

    // Targeted ChangeZone moves do not pick a set with the shared picker.
    why = reasonsOf(QStringLiteral(
        "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ Battlefield | WithTotalCMC$ 4\n"));
    EXPECT_TRUE(why.contains(QStringLiteral("param:ChangeZone.WithTotalCMC"))) << why.join(", ").toStdString();

    // An API with no summed-mana-value reader refuses the key.
    why = reasonsOf(QStringLiteral("A:SP$ Draw | NumCards$ 1 | WithTotalCMC$ 4\n"));
    EXPECT_TRUE(why.contains(QStringLiteral("param:Draw.WithTotalCMC"))) << why.join(", ").toStdString();
}
