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
    // The list is comma separated, so a script writes a name's own comma as a semicolon.
    EXPECT_EQ(spec.options, (QStringList{"Alpha One", "Beta Two", "Gamma, Three"}));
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
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card | AtRandom$ True")); // Q3c
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card | ExcludeChosen$ True"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ChooseFromList$ A,B | ValidCards$ Card.nonLand"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ Opponent | ValidCards$ Card.nonLand"));
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | Defined$ You | AtRandom$ True | ChooseFromList$ A,B")); // Q3c
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | Defined$ You | ChooseFromList$ A,B | ExcludeChosen$ True"));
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

TEST(NameCardSpecTest, ASpellNamesACardAndATargetedPlayersHandAndLibraryMovesReadIt)
{
    // Cranial Extraction and its kind: name a card, then exile every copy from the targeted player's graveyard,
    // hand and library. The hand and library moves count the target's cards.
    const char *text =
        "Name:Test Extraction\nManaCost:4 B\nTypes:Sorcery\n"
        "A:SP$ NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBYard\n"
        "SVar:DBYard:DB$ ChangeZoneAll | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Player | "
        "ChangeType$ Card.NamedCard | SubAbility$ DBHand\n"
        "SVar:DBHand:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | DefinedPlayer$ TargetedPlayer | "
        "ChangeType$ Card.NamedCard | ChangeNum$ NumInHand | Chooser$ You | SubAbility$ DBLib\n"
        "SVar:DBLib:DB$ ChangeZone | Origin$ Library | Destination$ Exile | DefinedPlayer$ Targeted | "
        "ChangeType$ Card.NamedCard | ChangeNum$ NumInLib | Chooser$ You | Shuffle$ True\n"
        "SVar:NumInLib:TargetedPlayer$CardsInLibrary\n"
        "SVar:NumInHand:TargetedPlayer$CardsInHand\n";
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(NameCardSpecTest, ASpellNamesACardAndAPickAcrossTheTargetsZonesReadsIt)
{
    // Ancient Vendetta: one hidden pick across the target's graveyard, hand and library.
    const char *text = "Name:Test Vendetta\nManaCost:4 B\nTypes:Sorcery\n"
                       "A:SP$ NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBPick\n"
                       "SVar:DBPick:DB$ ChangeZone | ValidTgts$ Opponent | ChangeType$ Card.NamedCard | "
                       "Origin$ Graveyard,Hand,Library | DefinedPlayer$ Targeted | Chooser$ You | Destination$ Exile | "
                       "ChangeNum$ 4 | Hidden$ True\n";
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(NameCardSpecTest, ACountTheServerCannotReadKeepsTheMultiZonePickManual)
{
    // Memoricide counts the target's cards across three zones; that count is not read yet.
    const char *text = "Name:Test Memoricide\nManaCost:4 B\nTypes:Sorcery\n"
                       "A:SP$ NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBPick\n"
                       "SVar:DBPick:DB$ ChangeZone | ValidTgts$ Player | ChangeType$ Card.NamedCard | "
                       "Origin$ Graveyard,Hand,Library | DefinedPlayer$ Targeted | Chooser$ You | Destination$ Exile | "
                       "ChangeNum$ NumTotal | Hidden$ True\n"
                       "SVar:NumTotal:Count$ValidGraveyard,Hand,Library Card.TargetedPlayerOwn\n";
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains("expr:ChangeZone.ChangeNum"))
        << s.abilities[0].reasons.join(",").toStdString();
}

TEST(NameCardSpecTest, ASpellNamesACardAndAGraveyardMoveReadsIt)
{
    // Dispossess: the graveyard pick has its own player target and counts that target's graveyard.
    const char *text =
        "Name:Test Dispossess\nManaCost:2 B\nTypes:Sorcery\n"
        "A:SP$ NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBYard\n"
        "SVar:DBYard:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Player | "
        "ChangeType$ Card.NamedCard | Chooser$ You | ChangeNum$ NumInYard | Hidden$ True | SubAbility$ DBHand\n"
        "SVar:DBHand:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | DefinedPlayer$ Targeted | "
        "ChangeType$ Card.NamedCard | ChangeNum$ NumInHand | Chooser$ You\n"
        "SVar:NumInYard:TargetedPlayer$CardsInGraveyard\n"
        "SVar:NumInHand:TargetedPlayer$CardsInHand\n";
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(",").toStdString();
}

TEST(NameCardSpecTest, ASpellLinkTheServerCannotHandTheNameToIsRefused)
{
    // An amount is worked out at resolve time with the name stored: the server can do that.
    EXPECT_TRUE(spellSupported("NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBD",
                               "SVar:DBD:DB$ GainLife | LifeAmount$ X\nSVar:X:Count$Valid Card.NamedCard"));
    // A selector the Pump handler would have to be handed the name for is not.
    EXPECT_FALSE(spellSupported("NameCard | Defined$ You | ValidCards$ Card.nonLand | SubAbility$ DBD",
                                "SVar:DBD:DB$ Pump | ValidTgts$ Card | NumAtt$ +1 | KW$ ChosenName"));
    const CardFace face =
        CardScript::parse(QStringLiteral("Name:T\nSVar:DBD:DB$ Pump | ValidTgts$ Card.NamedCard\n")).faces[0];
    EXPECT_TRUE(chosenNameSpellReaderReasons(ScriptAbility::parse(QStringLiteral("SP$ NameCard | SubAbility$ DBD")),
                                             &face.svars)
                    .contains("choose:spell-reader"));
}

TEST(NameCardSpecTest, SpellShapesOutsideTheSliceStayRefused)
{
    EXPECT_TRUE(spellSupported("NameCard | Defined$ You | ValidCards$ Card | AtRandom$ True")); // Q3c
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

// Q3c: NameCard at random, mana value filters, and the conjure that reads the name. Made-up cards.
namespace
{
ChooseSpec specWith(const char *link, const QMap<QString, QString> &svars)
{
    return ChooseSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ ") + QString::fromLatin1(link)), nullptr, &svars);
}

const QMap<QString, QString> kX = {{"X", "Count$xPaid"}};

FaceSupport supportOf(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
}

/// The reasons the SVar @p name of the card @p text gives as a link, judged with the face's SVars.
QStringList svarReasons(const char *text, const char *name)
{
    const CardFace face = CardScript::parse(QString::fromLatin1(text)).faces[0];
    return checkAbilityLink(ScriptAbility::parse(face.svars.value(QString::fromLatin1(name))), false, &face.svars);
}

const char *kConjurer =
    "Name:Test Conjurer\nManaCost:2 G\nTypes:Creature Elf\nPT:1/1\n"
    "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigName\n"
    "SVar:TrigName:DB$ NameCard | AtRandom$ True | ValidCards$ Creature.cmcEQX | SubAbility$ DBConjure\n"
    "SVar:DBConjure:DB$ MakeCard | Name$ ChosenName | Conjure$ True | Zone$ Battlefield | "
    "SubAbility$ DBClear\n"
    "SVar:DBClear:DB$ Cleanup | ClearNamedCard$ True\n"
    "SVar:X:Count$Valid Creature.YouCtrl\n";
} // namespace

TEST(NameCardSpecTest, ARandomNameFromAListNeedsNoPrompt)
{
    const ChooseSpec spec = specOf("NameCard | Defined$ You | AtRandom$ True | ChooseFromList$ Alpha One,Beta Two");
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_TRUE(spec.random);
    EXPECT_FALSE(spec.open);
    EXPECT_EQ(spec.options, (QStringList{"Alpha One", "Beta Two"}));
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | AtRandom$ True | ChooseFromList$ Alpha One,Beta Two"));
    // Another value is not a random pick, and ExcludeChosen stays manual.
    EXPECT_FALSE(specOf("NameCard | AtRandom$ False | ChooseFromList$ A,B").reasons.isEmpty());
    EXPECT_TRUE(specOf("NameCard | AtRandom$ True | ChooseFromList$ A,B | ExcludeChosen$ True")
                    .reasons.contains("choose:name-excludechosen"));
}

TEST(NameCardSpecTest, ARandomNameFromTheLibraryReadsAManaValueTest)
{
    const ChooseSpec spec = specWith("NameCard | AtRandom$ True | ValidCards$ Creature.cmcEQX", kX);
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_TRUE(spec.random);
    EXPECT_TRUE(spec.open);
    EXPECT_EQ(spec.validCards, QStringLiteral("Creature.cmcEQX"));
    EXPECT_TRUE(
        specWith("NameCard | AtRandom$ True | ValidCards$ Artifact.cmcEQM", {{"M", "Count$xPaid"}}).reasons.isEmpty());
    EXPECT_TRUE(specWith("NameCard | AtRandom$ True | ValidCards$ Planeswalker.Nissa", {}).reasons.isEmpty());
    EXPECT_TRUE(specWith("NameCard | AtRandom$ True | ValidCards$ Creature.cmcLE3", {}).reasons.isEmpty());
}

TEST(NameCardSpecTest, AVariableThePlanCannotFixStaysRefused)
{
    // No SVar of that name, none at all, or one that is not an amount the server computes.
    EXPECT_TRUE(specWith("NameCard | AtRandom$ True | ValidCards$ Creature.cmcEQY", kX)
                    .reasons.contains("choose:name-validcards"));
    EXPECT_TRUE(ChooseSpec::parse(ScriptAbility::parse("DB$ NameCard | AtRandom$ True | ValidCards$ Creature.cmcEQX"))
                    .reasons.contains("choose:name-validcards"));
    EXPECT_TRUE(specWith("NameCard | AtRandom$ True | ValidCards$ Creature.cmcEQX", {{"X", "Hocus$Pocus"}})
                    .reasons.contains("choose:name-validcards"));
    // A typed name (a prompt) still reads no mana value test, and a random pick needs a filter or a list.
    EXPECT_TRUE(specWith("NameCard | ValidCards$ Creature.cmcEQX", kX).reasons.contains("choose:name-validcards"));
    EXPECT_TRUE(specWith("NameCard | AtRandom$ True", kX).reasons.contains("choose:name-atrandom"));
    EXPECT_TRUE(specWith("NameCard | AtRandom$ True | ValidCards$ Creature.cmcZZX", kX)
                    .reasons.contains("choose:name-validcards"));
}

TEST(NameCardSpecTest, TheFaceFilterReadsManaValueAndSubtypes)
{
    const QHash<QString, int> three = {{"X", 3}};
    EXPECT_TRUE(nameFilterMatchesFace("Creature.cmcEQX", "Creature Bear", 3, three));
    EXPECT_FALSE(nameFilterMatchesFace("Creature.cmcEQX", "Creature Bear", 4, three));
    EXPECT_FALSE(nameFilterMatchesFace("Creature.cmcEQX", "Artifact", 3, three));
    EXPECT_FALSE(nameFilterMatchesFace("Creature.cmcEQX", "Creature Bear", 3, {})); // X unknown: fails
    EXPECT_TRUE(nameFilterMatchesFace("Card.cmcLE2", "Land", 2, {}));
    EXPECT_FALSE(nameFilterMatchesFace("Card.cmcLT2", "Land", 2, {}));
    EXPECT_TRUE(nameFilterMatchesFace("Card.cmcGE2+cmcNE5", "Land", 4, {}));
    EXPECT_TRUE(nameFilterMatchesFace("Planeswalker.Nissa", "Legendary Planeswalker Nissa", 0, {}));
    EXPECT_FALSE(nameFilterMatchesFace("Planeswalker.Nissa", "Legendary Planeswalker Chandra", 0, {}));
    EXPECT_EQ(nameFilterVariables("Creature.cmcEQX,Artifact.cmcLEY+cmcGEX,Card.cmcEQ3"), (QStringList{"X", "Y"}));
    // The old reader has no mana value to compare, so such a filter never passes it.
    EXPECT_FALSE(nameFilterMatches("Creature.cmcEQ0", "Creature Bear"));
}

TEST(NameCardSpecTest, RandomCandidatesComeFromTheLibraryFaces)
{
    CardScriptLibrary library;
    library.addScript("a", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
    library.addScript("b", "Name:Test Ogre\nManaCost:2 R\nTypes:Creature Ogre\nPT:3/3\n");
    library.addScript("c", "Name:Test Rock\nManaCost:3\nTypes:Artifact\n");
    library.addScript("d", "Name:Test Nissa\nManaCost:2 G G\nTypes:Legendary Planeswalker Nissa\nLoyalty:4\n");
    library.addScript(
        "e",
        "Name:Test Fire\nManaCost:R\nTypes:Instant\nAlternateMode:Split\nName:Test Ice\nManaCost:U\nTypes:Instant\n");
    EXPECT_EQ(randomNameCandidates(library, "Creature.cmcEQX", {{"X", 3}}), QStringList{"Test Ogre"});
    EXPECT_EQ(randomNameCandidates(library, "Creature.cmcEQX", {{"X", 2}}), QStringList{"Test Bear"});
    EXPECT_EQ(randomNameCandidates(library, "Creature.cmcEQX", {{"X", 4}}), QStringList{});
    EXPECT_EQ(randomNameCandidates(library, "Planeswalker.Nissa", {}), QStringList{"Test Nissa"});
    EXPECT_EQ(randomNameCandidates(library, "Artifact,Planeswalker", {}), (QStringList{"Test Nissa", "Test Rock"}));
    EXPECT_EQ(randomNameCandidates(library, "Instant", {}), QStringList{}); // a split card is not offered
}

TEST(NameCardSpecTest, ANameConjuredByAMakeCardOfTheSameChainIsSupported)
{
    EXPECT_TRUE(svarReasons(kConjurer, "TrigName").isEmpty());
    EXPECT_TRUE(svarReasons(kConjurer, "DBConjure").isEmpty())
        << svarReasons(kConjurer, "DBConjure").join(",").toStdString();
    EXPECT_TRUE(svarReasons(kConjurer, "DBClear").isEmpty());
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | AtRandom$ True | ValidCards$ Creature.cmcEQX | SubAbility$ DBM",
                            "SVar:DBM:DB$ MakeCard | Name$ ChosenName | Conjure$ True | Zone$ Battlefield\n"
                            "SVar:X:Count$Valid Creature.YouCtrl"));
}

TEST(NameCardSpecTest, AMakeCardOrPlayOfTheNameIsSupported)
{
    const QMap<QString, QString> play = {{"X", "Count$xPaid"}, {"DBP", "DB$ Play | CopyFromChosenName$ True"}};
    EXPECT_FALSE(specWith("NameCard | AtRandom$ True | ValidCards$ Creature.cmcEQX", play)
                     .reasons.contains("choose:name-reader"));
    const QMap<QString, QString> token = {{"X", "Count$xPaid"},
                                          {"DBM", "DB$ MakeCard | Name$ ChosenName | Zone$ None"}};
    EXPECT_FALSE(specWith("NameCard | AtRandom$ True | ValidCards$ Creature.cmcEQX", token)
                     .reasons.contains("choose:name-reader"));
    const QMap<QString, QString> notConjure = {{"X", "Count$xPaid"},
                                               {"DBM", "DB$ MakeCard | Name$ ChosenName | Zone$ Hand"}};
    EXPECT_FALSE(specWith("NameCard | AtRandom$ True | ValidCards$ Creature.cmcEQX", notConjure)
                     .reasons.contains("choose:name-reader"));
    const QMap<QString, QString> conjure = {{"X", "Count$xPaid"},
                                            {"DBM", "DB$ MakeCard | Name$ ChosenName | Conjure$ True | Zone$ Hand"}};
    EXPECT_FALSE(specWith("NameCard | AtRandom$ True | ValidCards$ Creature.cmcEQX", conjure)
                     .reasons.contains("choose:name-reader"));
    // A value reader that is not a MakeCard still is one.
    const QMap<QString, QString> value = {{"X", "Count$xPaid"}, {"DBP", "DB$ Pump | KW$ ChosenName"}};
    EXPECT_TRUE(specWith("NameCard | AtRandom$ True | ValidCards$ Creature.cmcEQX", value)
                    .reasons.contains("choose:name-reader"));
}

TEST(NameCardSpecTest, AMakeCardNeedsANameCardInItsFaceToReadChosenName)
{
    const char *noName = "Name:Test\nManaCost:1\nTypes:Artifact\nA:AB$ MakeCard | Cost$ T | Name$ ChosenName | "
                         "Conjure$ True | Zone$ Hand\n";
    const FaceSupport s = supportOf(noName);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].reasons.contains("makecard:name"));
    const char *other = "Name:Test\nManaCost:1\nTypes:Artifact\nA:AB$ MakeCard | Cost$ T | Name$ Other Card | Conjure$ "
                        "True | Zone$ Hand\n";
    EXPECT_TRUE(supportOf(other).abilities[0].reasons.isEmpty());
    EXPECT_TRUE(supportOf("Name:Test\nManaCost:1\nTypes:Artifact\nA:AB$ MakeCard | Cost$ T | Name$ ChosenName | "
                          "Conjure$ True | Zone$ None\n"
                          "SVar:N:DB$ NameCard | AtRandom$ True | ChooseFromList$ A,B\n")
                    .abilities[0]
                    .reasons.contains("zone:MakeCard.None"));
}
