// T5B enter-prompt replacements: an `R:Event$ Moved | Destination$ Battlefield` line whose `ReplaceWith$` body asks
// something as the permanent enters (devour-like sacrifice, enters-as-a-copy). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/etb_counter.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

CardFace faceOf(const QString &text)
{
    return CardScript::parse(text).faces[0];
}

const char *kDevourHead =
    "Name:Test Devourer\nManaCost:3 R\nTypes:Creature Dragon\nPT:1/1\n"
    "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DevourCreatsAndWalkers | "
    "ReplacementResult$ Updated | Description$ As CARDNAME enters, you may sacrifice any number of creatures and/or "
    "planeswalkers.\n"
    "SVar:DevourCreatsAndWalkers:DB$ Sacrifice | Defined$ You | Amount$ DevourSacX | SacValid$ "
    "Creature.Other,Planeswalker | SacMessage$ any number of creatures and/or planeswalkers | RememberSacrificed$ "
    "True | Optional$ True | SubAbility$ DevourCounters\n"
    "SVar:DevourCounters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ Devour2X | ETB$ True | "
    "SubAbility$ DevourCleanup\n"
    "SVar:DevourCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:DevourSacX:Count$Valid Creature.YouCtrl+Other,Planeswalker.YouCtrl\n"
    "SVar:Devour2X:Count$RememberedSize/Times.2\n";

const char *kCopyHead =
    "Name:Test Raider\nManaCost:1 U R\nTypes:Creature Shapeshifter Pirate\nPT:2/2\n"
    "R:Event$ Moved | Destination$ Battlefield | ValidCard$ Card.Self | Layer$ Copy | ReplacementResult$ Updated | "
    "Optional$ True | ReplaceWith$ DBCopy | CheckSVar$ RaidTest | Description$ If you attacked this turn, you may "
    "have CARDNAME enter as a copy of any creature on the battlefield.\n"
    "SVar:DBCopy:DB$ Clone | Choices$ Creature.Other\n"
    "SVar:RaidTest:Count$AttackersDeclared\n";

const char *kChoiceHead =
    "Name:Test Mold\nManaCost:4\nTypes:Artifact Creature Shapeshifter\nPT:*/*\n"
    "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | Layer$ Copy | ReplacementResult$ Updated | "
    "ReplaceWith$ MoldChoice | Description$ As CARDNAME enters, it becomes your choice of a 3/3 or a 2/2 with "
    "flying.\n"
    "SVar:MoldChoice:DB$ GenericChoice | Defined$ You | Choices$ GroundMold,AirMold\n"
    "SVar:GroundMold:DB$ Clone | Defined$ Self | SetPower$ 3 | SetToughness$ 3 | SpellDescription$ CARDNAME is 3/3.\n"
    "SVar:AirMold:DB$ Clone | Defined$ Self | SetPower$ 2 | SetToughness$ 2 | AddKeywords$ Flying | SpellDescription$ "
    "CARDNAME is 2/2 with flying.\n";

} // namespace

TEST(ReplEtbPrompts, DevourLineIsAnEnterPromptTheDevourReaderTakes)
{
    const CardFace face = faceOf(QString::fromLatin1(kDevourHead));
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements.first());
    ASSERT_EQ(spec.kind, ReplacementSpec::EnterPromptLine);
    EXPECT_EQ(spec.enterPrompt().kind, ReplacementSpec::EnterPrompt::Kind::Devour);
    EXPECT_TRUE(spec.enterPrompt().reasons.isEmpty()) << spec.enterPrompt().reasons.join(", ").toStdString();
    EXPECT_EQ(spec.enterPrompt().perSacrifice, 2);
    EXPECT_EQ(spec.enterPrompt().sacrificeSelector, QString("Creature.Other,Planeswalker"));
    const EtbDevour devour = EtbDevour::parseFace(face);
    EXPECT_TRUE(devour.isValid());
    EXPECT_EQ(devour.perCreature, 2);
    EXPECT_EQ(devour.selector, QString("Creature.Other,Planeswalker"));
    EXPECT_FALSE(checkSupport(face).etbVetoed);
}

TEST(ReplEtbPrompts, DevourLineWithAnUnreadCounterAmountStaysVetoed)
{
    QString text = QString::fromLatin1(kDevourHead);
    text.replace(QStringLiteral("SVar:Devour2X:Count$RememberedSize/Times.2"),
                 QStringLiteral("SVar:Devour2X:Count$NoSuchThing"));
    const CardFace face = faceOf(text);
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements.first());
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
    EXPECT_FALSE(spec.enterPrompt().reasons.isEmpty());
    EXPECT_TRUE(checkSupport(face).etbVetoed);
}

TEST(ReplEtbPrompts, DevourLineWithAFixedAmountStaysVetoed)
{
    QString text = QString::fromLatin1(kDevourHead);
    text.replace(QStringLiteral("Amount$ DevourSacX"), QStringLiteral("Amount$ 1"));
    const CardFace face = faceOf(text);
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements.first());
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
    EXPECT_TRUE(checkSupport(face).etbVetoed);
}

TEST(ReplEtbPrompts, SacrificeLandWithoutCounterFollowUpIsNotADevourLine)
{
    // Lotus Vale: sacrifice two lands on enter; not an Optional$ / PutCounter devour.
    const CardFace face = faceOf(
        QStringLiteral("Name:Test Vale\nTypes:Land\n"
                       "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ValeSac | "
                       "ReplacementResult$ Updated\n"
                       "SVar:ValeSac:DB$ Sacrifice | Defined$ You | SacValid$ Land | Amount$ 2\n"));
    EXPECT_FALSE(EtbDevour::parseFace(face).unsupported.contains(QStringLiteral("etbdevour:shape")));
}

TEST(ReplEtbPrompts, CopyLineIsAnEnterPromptTheCopyReaderTakes)
{
    const CardFace face = faceOf(QString::fromLatin1(kCopyHead));
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements.first());
    ASSERT_EQ(spec.kind, ReplacementSpec::EnterPromptLine);
    EXPECT_EQ(spec.enterPrompt().kind, ReplacementSpec::EnterPrompt::Kind::Copy);
    EXPECT_TRUE(spec.enterPrompt().reasons.isEmpty()) << spec.enterPrompt().reasons.join(", ").toStdString();
    EXPECT_TRUE(spec.enterPrompt().optional);
    EXPECT_EQ(spec.enterPrompt().checkSvar, QString("RaidTest"));
    const EtbCopySpec copy = EtbCopySpec::parse(face);
    EXPECT_TRUE(copy.isReadable()) << copy.unsupported.join(", ").toStdString();
    EXPECT_TRUE(copy.optional);
    EXPECT_EQ(copy.checkSvar, QString("RaidTest"));
    EXPECT_EQ(copy.clone.choices, QString("Creature.Other"));
    EXPECT_FALSE(checkSupport(face).etbVetoed);
}

TEST(ReplEtbPrompts, CopyLineWhoseGateIsNotAComputableCountStaysVetoed)
{
    QString text = QString::fromLatin1(kCopyHead);
    text.replace(QStringLiteral("SVar:RaidTest:Count$AttackersDeclared"),
                 QStringLiteral("SVar:RaidTest:Count$NoSuchThing"));
    const CardFace face = faceOf(text);
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements.first());
    EXPECT_EQ(spec.kind, ReplacementSpec::Unsupported);
    EXPECT_FALSE(spec.enterPrompt().reasons.isEmpty());
    EXPECT_TRUE(checkSupport(face).etbVetoed);
}

TEST(ReplEtbPrompts, ChoiceLineIsAnEnterPromptTheChooseReaderTakes)
{
    const CardFace face = faceOf(QString::fromLatin1(kChoiceHead));
    const ReplacementSpec spec = ReplacementSpec::parse(face, face.replacements.first());
    ASSERT_EQ(spec.kind, ReplacementSpec::EnterPromptLine);
    EXPECT_EQ(spec.enterPrompt().kind, ReplacementSpec::EnterPrompt::Kind::Choice);
    EXPECT_TRUE(spec.enterPrompt().reasons.isEmpty()) << spec.enterPrompt().reasons.join(", ").toStdString();
    EXPECT_EQ(spec.enterPrompt().choices, (QStringList{"GroundMold", "AirMold"}));
    const EtbChooseSpec choose = EtbChooseSpec::parse(face);
    EXPECT_TRUE(choose.isReadable()) << choose.unsupported.join(", ").toStdString();
    EXPECT_EQ(choose.branchSvars, (QStringList{"GroundMold", "AirMold"}));
    EXPECT_FALSE(checkSupport(face).etbVetoed);
}
