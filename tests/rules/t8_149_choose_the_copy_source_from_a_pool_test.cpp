// t8-149: choose the copy source from a pool. A CopyPermanent naming `ValidSupportedCopy$ <selector>` with
// `RandomCopied$ True` copies a random card of the scripts passing the selector (Momir, Pool of Vigorous Growth).
// Scripts are made-up cards; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/copy_spec.h>

using namespace rules;

namespace
{

CopySpec parseLine(const char *line, const char *svars = "SVar:X:Count$xPaid\n")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nA:") + QString::fromUtf8(line) +
                         QLatin1Char('\n') + QString::fromUtf8(svars);
    const CardFace face = CardScript::parse(text).faces.value(0);
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(face.abilities.value(0), face.svars, spec));
    return spec;
}

} // namespace

TEST(T8149PoolCopy, RandomPoolPickIsReadWithItsSelector)
{
    const CopySpec spec = parseLine("AB$ CopyPermanent | Cost$ X T | ValidSupportedCopy$ Creature.cmcEQX | "
                                    "RandomCopied$ True | RandomNum$ 1");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.validSupportedCopy, QStringLiteral("Creature.cmcEQX"));
    EXPECT_TRUE(spec.randomCopied);
}

TEST(T8149PoolCopy, EquipmentSelectorWithLessThanIsRead)
{
    const CopySpec spec =
        parseLine("DB$ CopyPermanent | ValidSupportedCopy$ Equipment.cmcLTX | RandomCopied$ True | RandomNum$ 1");
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
}

TEST(T8149PoolCopy, ChosenPickWithoutRandomStaysManual)
{
    const CopySpec spec = parseLine("DB$ CopyPermanent | ValidSupportedCopy$ Creature.cmcEQX");
    EXPECT_FALSE(spec.isSupported());
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("param:CopyPermanent.ValidSupportedCopy")));
}

TEST(T8149PoolCopy, SeveralRandomCardsStayManual)
{
    const CopySpec spec =
        parseLine("DB$ CopyPermanent | ValidSupportedCopy$ Creature.cmcEQX | RandomCopied$ True | RandomNum$ 2");
    EXPECT_FALSE(spec.isSupported());
}

TEST(T8149PoolCopy, UnknownMathVariableStaysManual)
{
    const CopySpec spec = parseLine("DB$ CopyPermanent | ValidSupportedCopy$ Creature.cmcEQY | RandomCopied$ True",
                                    "SVar:X:Count$xPaid\n");
    EXPECT_FALSE(spec.isSupported());
}

TEST(T8149PoolCopy, PoolAndNamedSourceTogetherStayManual)
{
    const CopySpec spec = parseLine(
        "DB$ CopyPermanent | Defined$ Self | ValidSupportedCopy$ Creature.cmcEQX | RandomCopied$ True");
    EXPECT_FALSE(spec.isSupported());
}

TEST(T8149PoolCopy, PoolCandidatesFollowTheSelectorAndTheMathVariable)
{
    CardScriptLibrary library;
    library.addScript("a", "Name:Two Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
    library.addScript("b", "Name:Other Two\nManaCost:1 U\nTypes:Creature Wizard\nPT:1/1\n");
    library.addScript("c", "Name:Three Bear\nManaCost:2 G\nTypes:Creature Bear\nPT:3/3\n");
    library.addScript("d", "Name:Two Spell\nManaCost:1 R\nTypes:Instant\n");
    QStringList pool = randomNameCandidates(library, QStringLiteral("Creature.cmcEQX"), {{"X", 2}});
    pool.sort();
    EXPECT_EQ(pool, (QStringList{"Other Two", "Two Bear"}));
}

TEST(T8149PoolCopy, SourceLineWithNothingNamedIsStillRefused)
{
    const CopySpec spec = parseLine("DB$ CopyPermanent | NumCopies$ 1");
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("source:CopyPermanent")));
}
