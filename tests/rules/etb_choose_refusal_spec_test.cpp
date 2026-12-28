/** @file etb_choose_refusal_spec_test.cpp
 *  @brief #4488: an "as this enters, ..." decision is asked or refused, never read as "no choice". Made-up cards.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

CardFace faceWith(const QString &link, const QString &tail = {}, const QString &more = {})
{
    return CardScript::parse(QStringLiteral("Name:Test Chooser\nManaCost:2\nTypes:Artifact\n"
                                            "K:ETBReplacement:Other:Pick%1\nSVar:Pick:%2\n%3")
                                 .arg(tail, link, more))
        .faces.first();
}

const KeywordSupport *enterLine(const FaceSupport &support)
{
    for (const KeywordSupport &line : support.keywordLines) {
        if (line.family == QLatin1String("ETBReplacement")) {
            return &line;
        }
    }
    return nullptr;
}

TEST(EtbChooseRefusal, EveryChoosingApiIsPresentWhateverItsParameters)
{
    // Guard: no early return may drop one of these. Each is tried plain, with an unknown key, for another chooser,
    // with a longer line, and behind a link that chooses nothing.
    const QStringList apis = {"ChooseType",    "ChooseColor", "NameCard",        "ChoosePlayer",    "ChooseNumber",
                              "ChooseEvenOdd", "ChooseCard",  "ChooseDirection", "GenericChoice",   "ChooseSource",
                              "ChooseSector",  "Draft",       "ChooseGenericX",  "VillainousChoice"};
    for (const QString &api : apis) {
        const QString link = QStringLiteral("DB$ %1").arg(api);
        EXPECT_TRUE(EtbChooseSpec::parse(faceWith(link)).present) << api.toStdString();
        for (const QString &odd : {link + QStringLiteral(" | Mystery$ True"),
                                   link + QStringLiteral(" | Defined$ Player.Opponent | Mystery$ True"),
                                   link + QStringLiteral(" | SubAbility$ Missing")}) {
            const EtbChooseSpec spec = EtbChooseSpec::parse(faceWith(odd));
            EXPECT_TRUE(spec.present) << odd.toStdString();
            EXPECT_FALSE(spec.isReadable()) << odd.toStdString();
        }
        EXPECT_FALSE(EtbChooseSpec::parse(faceWith(link, QStringLiteral(":Optional"))).isReadable());
        EXPECT_TRUE(EtbChooseSpec::parse(faceWith(link, QStringLiteral(":Optional"))).present);
        const EtbChooseSpec later = EtbChooseSpec::parse(
            faceWith(QStringLiteral("DB$ RevealHand | Defined$ Player.Opponent | SubAbility$ Then"), {},
                     QStringLiteral("SVar:Then:%1\n").arg(link)));
        EXPECT_TRUE(later.present) << api.toStdString();
        EXPECT_FALSE(later.isReadable()) << api.toStdString();
    }
}

TEST(EtbChooseRefusal, AnUnreadParameterIsRefused)
{
    for (const char *link :
         {"DB$ ChooseNumber | Defined$ You | Mystery$ True", "DB$ ChooseNumber | Defined$ Opponent",
          "DB$ ChooseNumber | Defined$ You | Secretly$ True", "DB$ ChooseNumber | Defined$ You | Max$ X",
          "DB$ ChooseEvenOdd | Defined$ Opponent", "DB$ ChooseEvenOdd | Mystery$ True",
          "DB$ ChooseDirection | Defined$ Opponent", "DB$ ChooseDirection | Mystery$ True"}) {
        const EtbChooseSpec spec = EtbChooseSpec::parse(faceWith(QString::fromLatin1(link)));
        EXPECT_TRUE(spec.present) << link;
        EXPECT_FALSE(spec.isReadable()) << link;
    }
    // The plain forms are still read.
    for (const char *link : {"DB$ ChooseNumber | Defined$ You", "DB$ ChooseEvenOdd", "DB$ ChooseDirection"}) {
        EXPECT_TRUE(EtbChooseSpec::parse(faceWith(QString::fromLatin1(link))).isReadable()) << link;
    }
}

TEST(EtbChooseRefusal, OtherLinesThatNeedADecisionAreRefused)
{
    for (const char *link :
         {"DB$ PutCounter | ETB$ True | CounterType$ Flying,First Strike",
          "DB$ PutCounter | ETB$ True | UpTo$ True | CounterType$ SHOE | CounterNum$ 2",
          "DB$ Sacrifice | Amount$ X | SacValid$ Forest | Optional$ True",
          "DB$ Attach | Object$ Self | Choices$ Creature.YouCtrl",
          "DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ChangeType$ Creature | Hidden$ True",
          "DB$ Reveal | RevealValid$ Card.Artifact+YouCtrl | AnyNumber$ True"}) {
        const EtbChooseSpec spec = EtbChooseSpec::parse(faceWith(QString::fromLatin1(link)));
        EXPECT_TRUE(spec.present) << link;
        EXPECT_FALSE(spec.isReadable()) << link;
    }
    EXPECT_TRUE(EtbChooseSpec::parse(faceWith("DB$ Tap | ETB$ True | Defined$ Self", ":Optional")).present);
    // A line whose SVar can't be read may be a choice.
    EXPECT_TRUE(EtbChooseSpec::parse(faceWith("garbage")).present);
}

TEST(EtbChooseRefusal, LinesThatChooseNothingStayAsTheyAre)
{
    for (const char *link :
         {"DB$ Mill | Defined$ You | NumCards$ 4", "DB$ Discard | Mode$ Hand", "DB$ Tap | ETB$ True | Defined$ Self",
          "DB$ PutCounter | ETB$ True | CounterType$ P1P1 | CounterNum$ 1", "DB$ AlterAttribute | Attributes$ Prepared",
          "DB$ RollDice | Sides$ 6 | ResultSVar$ X"}) {
        EXPECT_FALSE(EtbChooseSpec::parse(faceWith(QString::fromLatin1(link))).present) << link;
    }
    // About the other creatures that enter, not about this card.
    EXPECT_FALSE(EtbChooseSpec::parse(faceWith("DB$ PutCounter | ETB$ True | Defined$ ReplacedCard | CounterType$ "
                                               "P1P1,Flying | CounterNum$ 1",
                                               ":Mandatory:Battlefield:Creature.YouCtrl+Other"))
                     .present);
}

TEST(EtbChooseRefusal, AGateIsKeptOnlyWhileItCoversEveryChoice)
{
    const QString counters = QStringLiteral("DB$ PutCounter | ETB$ True | CounterType$ P1P1,Flying");
    const QString tail = QStringLiteral(":Mandatory::Card.Self+escaped");
    EXPECT_EQ(EtbChooseSpec::parse(faceWith(counters, tail)).gate, QStringLiteral("Card.Self+escaped"));
    EXPECT_TRUE(EtbChooseSpec::parse(faceWith(counters)).gate.isEmpty());
    // A second choice that is for every entry must not be dropped with the first.
    const EtbChooseSpec both = EtbChooseSpec::parse(
        faceWith(counters, tail, QStringLiteral("K:ETBReplacement:Other:Also\nSVar:Also:DB$ ChooseColor\n")));
    EXPECT_TRUE(both.present);
    EXPECT_FALSE(both.isReadable());
    EXPECT_TRUE(both.gate.isEmpty());
}

TEST(EtbChooseRefusal, ALoopingChainEnds)
{
    EXPECT_FALSE(EtbChooseSpec::parse(faceWith("DB$ Mill | SubAbility$ Pick")).present);
}

TEST(EtbChooseRefusal, TheReasonSaysWhatToChoose)
{
    const EtbChooseSpec first = EtbChooseSpec::parse(
        faceWith("DB$ ChooseNumber | Mystery$ True | SpellDescription$ As CARDNAME enters, choose a number."));
    EXPECT_TRUE(first.refusalReason(QStringLiteral("Test Chooser"))
                    .startsWith(QStringLiteral("As Test Chooser enters, choose a number.")));
    // The text of a later link, and of both choices.
    const EtbChooseSpec later = EtbChooseSpec::parse(
        faceWith("DB$ Cleanup | ClearRemembered$ True | SubAbility$ Then", {},
                 "SVar:Then:DB$ ChooseCard | SpellDescription$ Exile a card.\nK:ETBReplacement:Other:Also\n"
                 "SVar:Also:DB$ ChooseColor | SpellDescription$ Choose a color.\n"));
    EXPECT_TRUE(later.refusalReason({}).startsWith(QStringLiteral("Exile a card. Choose a color. (")));
    // No text on the line: the reason codes alone.
    const EtbChooseSpec bare = EtbChooseSpec::parse(faceWith("DB$ ChooseCard"));
    EXPECT_EQ(bare.refusalReason(QStringLiteral("Test Chooser")), bare.unsupported.join(QStringLiteral(", ")));
}

TEST(EtbChooseRefusal, TheSupportCheckReadsTheSameSpec)
{
    for (const char *link : {"DB$ ChooseCard | Choices$ Creature", "DB$ ChooseNumber | Mystery$ True"}) {
        const CardFace face = faceWith(QString::fromLatin1(link));
        const FaceSupport support = checkSupport(face);
        const KeywordSupport *line = enterLine(support);
        ASSERT_NE(line, nullptr);
        EXPECT_TRUE(line->recognised) << link;
        EXPECT_FALSE(line->parsed) << link;
        EXPECT_FALSE(line->reasons.isEmpty()) << link;
        EXPECT_FALSE(support.hasAutomatedEtb(face)) << link;
        EXPECT_FALSE(keywordGaps(face, support).isEmpty()) << link << ": shown as fully automated";
    }
    const CardFace plain = faceWith("DB$ ChooseColor | Defined$ You");
    const FaceSupport good = checkSupport(plain);
    ASSERT_NE(enterLine(good), nullptr);
    EXPECT_TRUE(enterLine(good)->parsed);
    EXPECT_TRUE(good.hasAutomatedEtb(plain));
    EXPECT_TRUE(keywordGaps(plain, good).isEmpty());
}

} // namespace
