// E6: NameCard from a fixed list: the support check, the shapes that stay manual, and the reader refusal.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supportedAb(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nA:AB$ ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

ChooseSpec specOf(const char *link)
{
    return ChooseSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ ") + QString::fromLatin1(link)));
}
} // namespace

TEST(NameCardSpecTest, AFixedListIsOfferedAsTheOptions)
{
    const ChooseSpec spec = specOf("NameCard | Defined$ You | ChooseFromList$ Alpha One,Beta Two, Gamma; Three");
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_EQ(spec.kind, ChooseSpec::Name);
    EXPECT_EQ(spec.options, (QStringList{"Alpha One", "Beta Two", "Gamma; Three"}));
}

TEST(NameCardSpecTest, ANameFromAFixedListIsSupported)
{
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | Defined$ You | ChooseFromList$ Alpha One,Beta Two"));
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | ChooseFromList$ Alpha One,Beta Two | SubAbility$ DBL",
                            "SVar:DBL:DB$ GainLife | LifeAmount$ 1"));
}

TEST(NameCardSpecTest, ATypedNameWithAFilterIsSupported)
{
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card.nonLand"));
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card.nonBasic+nonLand | "
                            "ValidDescription$ nonland | SelectPrompt$ Name a spell"));
    const ChooseSpec spec = specOf("NameCard | Defined$ You | ValidCards$ Creature,Planeswalker | "
                                   "SelectPrompt$ Name it | ValidDescription$ creature");
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_TRUE(spec.open);
    EXPECT_TRUE(spec.options.isEmpty());
    EXPECT_EQ(spec.validCards, QStringLiteral("Creature,Planeswalker"));
    EXPECT_EQ(spec.promptText, QStringLiteral("Name it"));
    EXPECT_EQ(spec.validDescription, QStringLiteral("creature"));
}

TEST(NameCardSpecTest, FiltersWeCannotReadStayRefused)
{
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card.cmcEQ3"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card.nonFoo"));
    EXPECT_TRUE(specOf("NameCard | Defined$ You | ValidCards$ Card.cmcEQX").reasons.contains("choose:name-validcards"));
}

TEST(NameCardSpecTest, TheFilterReadsTypeWords)
{
    EXPECT_TRUE(nameFilterMatches("Card.nonLand", "Creature Bear"));
    EXPECT_FALSE(nameFilterMatches("Card.nonLand", "Land"));
    EXPECT_FALSE(nameFilterMatches("Card.nonLand", "Artifact Land"));
    EXPECT_TRUE(nameFilterMatches("Card.nonBasic", "Legendary Land"));
    EXPECT_FALSE(nameFilterMatches("Card.nonBasic", "Basic Land Forest"));
    EXPECT_TRUE(nameFilterMatches("Creature,Planeswalker", "Legendary Planeswalker Ersta"));
    EXPECT_FALSE(nameFilterMatches("Creature,Planeswalker", "Artifact"));
    EXPECT_TRUE(nameFilterMatches("Card.nonBasic+nonLand", "Artifact"));
    EXPECT_FALSE(nameFilterMatches("Card.nonBasic+nonLand", "Land"));
}

TEST(NameCardSpecTest, ATypedNameIsLookedUpAndKeepsTheCardsOwnName)
{
    CardScriptLibrary library;
    library.addScript("bear", QStringLiteral("Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"));
    library.addScript("wild", QStringLiteral("Name:Test Wild\nManaCost:\nTypes:Land\n"));
    library.addScript("fire", QStringLiteral("Name:Test Fire\nManaCost:1 R\nTypes:Instant\nAlternateMode:Split\n"
                                             "ALTERNATE\nName:Test Ice\nManaCost:1 U\nTypes:Land\n"));
    const NamedCardResult ok = resolveTypedCardName(library, "tEsT bEaR", "Card.nonLand");
    EXPECT_EQ(ok.status, NamedCardResult::Ok);
    EXPECT_EQ(ok.name, QStringLiteral("Test Bear"));
    EXPECT_EQ(resolveTypedCardName(library, "  Test Bear ", "Card.nonLand").name, QStringLiteral("Test Bear"));
    EXPECT_EQ(resolveTypedCardName(library, "Nobody Home", "Card").status, NamedCardResult::Unknown);
    EXPECT_EQ(resolveTypedCardName(library, "", "Card").status, NamedCardResult::Unknown);
    EXPECT_EQ(resolveTypedCardName(library, "Test Wild", "Card.nonLand").status, NamedCardResult::Forbidden);
    // One half of a split card is named by its own name and checked on its own types.
    EXPECT_EQ(resolveTypedCardName(library, "test fire", "Card.nonLand").name, QStringLiteral("Test Fire"));
    EXPECT_EQ(resolveTypedCardName(library, "Test Ice", "Card.nonLand").status, NamedCardResult::Forbidden);
    EXPECT_EQ(resolveTypedCardName(library, "Test Ice", "Land").name, QStringLiteral("Test Ice"));
    // The joined name does not say which half.
    EXPECT_EQ(resolveTypedCardName(library, "Test Fire // Test Ice", "Card").status, NamedCardResult::Unknown);
}

TEST(NameCardSpecTest, RandomAndListShapesStayRefused)
{
    // N3: no list and no filter is a free name of any card, typed like a filtered one.
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | Defined$ You"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card | AtRandom$ True"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card | ExcludeChosen$ True"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ChooseFromList$ A,B | ValidCards$ Card.nonLand"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ Opponent | ValidCards$ Card.nonLand"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | AtRandom$ True | ChooseFromList$ A,B"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ChooseFromList$ A,B | ExcludeChosen$ True"));
    EXPECT_FALSE(
        supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card | ChooseFromDefinedCards$ Remembered"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ Opponent | ChooseFromList$ A,B"));
}

TEST(NameCardSpecTest, AChainThatReadsTheNameAsAValueStaysRefused)
{
    // `Card.NamedCard` selectors are read since E7; the name as a value (`ChosenName`) is not.
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBR",
                             "SVar:DBR:DB$ Pump | ValidTgts$ Card | NumAtt$ +1 | KW$ ChosenName"));
}

namespace
{
bool spellSupported(const char *ability, const char *svars = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(svars);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(NameCardSpecTest, ASpellKeepsTheNameForItsResolveAndTheMassLinksMayReadIt)
{
    EXPECT_TRUE(spellSupported("NameCard | Defined$ You | ChooseFromList$ A,B"));
    EXPECT_TRUE(spellSupported("NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBD",
                               "SVar:DBD:DB$ DestroyAll | ValidCards$ Card.NamedCard"));
    EXPECT_TRUE(spellSupported("NameCard | Defined$ You | ChooseFromList$ A,B | SubAbility$ DBD",
                               "SVar:DBD:DB$ ChangeZoneAll | ChangeType$ Card.NamedCard | Origin$ Battlefield | "
                               "Destination$ Hand"));
}

TEST(NameCardSpecTest, AHiddenZoneMoveMayReadTheName)
{
    EXPECT_TRUE(spellSupported("NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBG",
                               "SVar:DBG:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                               "ChangeType$ Card.NamedCard | ChangeNum$ 1 | Hidden$ True"));
}

TEST(NameCardSpecTest, ASpellLinkTheServerCannotHandTheNameToIsRefused)
{
    EXPECT_FALSE(spellSupported("NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBD",
                                "SVar:DBD:DB$ GainLife | LifeAmount$ X\nSVar:X:Count$Valid Card.NamedCard"));
    EXPECT_FALSE(spellSupported("NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBD",
                                "SVar:DBD:DB$ Pump | ValidTgts$ Card | NumAtt$ +1 | KW$ ChosenName"));
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:T\nSVar:DBD:DB$ Draw | NumCards$ Count$Valid Card.NamedCard\n"))
            .faces[0];
    EXPECT_TRUE(chosenNameSpellReaderReasons(ScriptAbility::parse(QStringLiteral("SP$ NameCard | SubAbility$ DBD")),
                                             &face.svars)
                    .contains("choose:spell-reader"));
}

TEST(NameCardSpecTest, SpellShapesOutsideTheSliceStayRefused)
{
    EXPECT_FALSE(spellSupported("NameCard | Defined$ You | ValidCards$ Card | AtRandom$ True"));
    EXPECT_FALSE(spellSupported("NameCard | Defined$ Opponent | ValidCards$ Card.nonLand"));
    EXPECT_FALSE(spellSupported("NameCard | Defined$ You | ValidCards$ Card.cmcEQ3"));
}

// N3: "As ~ enters, choose a card name" (K:ETBReplacement:Other:<SVar> of a NameCard link).
namespace
{
EtbChooseSpec etbSpec(const char *link, const char *extra = "")
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nK:ETBReplacement:Other:DBN\nSVar:DBN:DB$ ") +
        QString::fromLatin1(link) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const CardFace face = CardScript::parse(text).faces[0];
    return EtbChooseSpec::parse(face);
}
} // namespace

TEST(NameCardSpecTest, AnEntersNameIsReadAndWithNoFilterAnyCardMayBeNamed)
{
    const EtbChooseSpec any = etbSpec("NameCard | Defined$ You | AILogic$ PithingNeedle");
    EXPECT_TRUE(any.present);
    EXPECT_TRUE(any.isReadable()) << any.unsupported.join(",").toStdString();
    const ChooseSpec open = ChooseSpec::parse(any.link);
    EXPECT_TRUE(open.open);
    EXPECT_EQ(open.validCards, QStringLiteral("Card"));
    EXPECT_TRUE(nameFilterMatches(open.validCards, "Land"));
    EXPECT_TRUE(etbSpec("NameCard | Defined$ You | ValidCards$ Card.nonLand | ValidDescription$ nonland").isReadable());
    EXPECT_TRUE(etbSpec("NameCard | Defined$ You | ValidCards$ Card.Land+nonBasic").isReadable());
    EXPECT_TRUE(etbSpec("NameCard | Defined$ You | ChooseFromList$ Alpha One,Beta Two").isReadable());
}

TEST(NameCardSpecTest, AnEntersNameTheServerCannotAskStaysRefusedWithAReason)
{
    for (const char *link :
         {"NameCard | Defined$ You | ValidCards$ Card.cmcEQ3", "NameCard | Defined$ Opponent",
          "NameCard | Defined$ You | AtRandom$ True | ValidCards$ Card",
          "NameCard | Defined$ You | ValidCards$ Card.nonLand | ChooseFromDefinedCards$ Remembered"}) {
        const EtbChooseSpec spec = etbSpec(link);
        EXPECT_TRUE(spec.present) << link;
        EXPECT_FALSE(spec.isReadable()) << link;
        ASSERT_FALSE(spec.unsupported.isEmpty()) << link;
        EXPECT_TRUE(spec.unsupported.first().startsWith("etbchoose:")) << link;
    }
    // A reader of the name as a value stays manual.
    EXPECT_FALSE(etbSpec("NameCard | Defined$ You", "SVar:X:Count$ChosenName\n").isReadable());
    // `Optional` and similar variants are not read.
    const CardFace variant =
        CardScript::parse(QStringLiteral("Name:T\nTypes:Artifact\nK:ETBReplacement:Other:DBN:Optional\n"
                                         "SVar:DBN:DB$ NameCard | Defined$ You\n"))
            .faces[0];
    EXPECT_FALSE(EtbChooseSpec::parse(variant).isReadable());
}
