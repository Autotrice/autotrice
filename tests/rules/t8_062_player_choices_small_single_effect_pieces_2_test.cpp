// t8-062: the small player-choice pieces (Draw Reveal, Repeat/RepeatEach optional steps, random
// targets, any-number picks, secret numbers and choices, random copies). Scripts are made-up cards in
// Forge's syntax; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

/// Every reason one made-up face raises, comma joined: the abilities' own and the static/replacement vetoes.
QString faceReasons(const char *lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + QString::fromLatin1(lines);
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons.join(QStringLiteral(","));
}

QString linkReasons(const char *ability, const QMap<QString, QString> *svars = nullptr)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(ability)), false, svars).join(QStringLiteral(","));
}

} // namespace

// DRAW-REVEAL: the drawn cards are shown to everyone. Forge writes both True and All for the same reveal.

TEST(T8PlayerChoicesPieces2, DrawRevealIsReadWithTrueOrAll)
{
    EXPECT_EQ(linkReasons("SP$ Draw | NumCards$ 1 | Reveal$ True"), QString());
    EXPECT_EQ(linkReasons("SP$ Draw | NumCards$ 1 | Reveal$ All"), QString());
}

TEST(T8PlayerChoicesPieces2, DrawRevealWithAnotherValueStaysManual)
{
    EXPECT_TRUE(linkReasons("SP$ Draw | NumCards$ 1 | Reveal$ False").contains("param:Draw.Reveal"));
    EXPECT_TRUE(linkReasons("SP$ Draw | NumCards$ 1 | Reveal$ Hand").contains("param:Draw.Reveal"));
}

TEST(T8PlayerChoicesPieces2, ADrawThatRemembersAndRevealsIsRead)
{
    // The shape of the draw-and-reveal cards: remember what was drawn, reveal it, then the drawer discards it.
    EXPECT_EQ(faceReasons("A:SP$ Draw | NumCards$ 1 | Reveal$ All | RememberDrawn$ True | SubAbility$ DBDiscard\n"
                          "SVar:DBDiscard:DB$ Discard | Mode$ TgtChoose | Defined$ You\n"),
              QString());
}

// The pieces this slice cannot run yet stay manual with their own reason, so a later slice sees them.

TEST(T8PlayerChoicesPieces2, DrawRememberedWithADefinedDiscardIsRead)
{
    // The discard takes exactly the remembered cards (Mode$ Defined): the resolver names that set, so nobody is asked.
    EXPECT_EQ(faceReasons("A:SP$ Draw | NumCards$ 1 | Reveal$ All | RememberDrawn$ True | SubAbility$ DBDiscard\n"
                          "SVar:DBDiscard:DB$ Discard | Mode$ Defined | Defined$ You | DefinedCards$ Remembered\n"),
              QString());
}

TEST(T8PlayerChoicesPieces2, RepeatOptionalIsRead)
{
    // T8-514: the resolver asks between passes (the question is planned, not a refusal).
    EXPECT_EQ(faceReasons("A:SP$ Repeat | MaxRepeat$ 2 | RepeatSubAbility$ DBX | RepeatOptional$ True\n"
                          "SVar:DBX:DB$ Draw | NumCards$ 1\n"),
              QString());
}

TEST(T8PlayerChoicesPieces2, RepeatEachOptionalPerPlayerIsRead)
{
    // T8-456: the per-player "may" question is asked of each pass player by the resolver.
    EXPECT_EQ(faceReasons("A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBX | "
                          "RepeatOptionalForEachPlayer$ True\n"
                          "SVar:DBX:DB$ Draw | NumCards$ 1\n"),
              QString());
}

TEST(T8PlayerChoicesPieces2, PreventDamageRandomRecipientIsRead)
{
    EXPECT_TRUE(linkReasons("SP$ PreventDamage | Amount$ 3 | Random$ True | CardChoices$ Creature | "
                            "PlayerChoices$ Player")
                    .isEmpty());
    EXPECT_TRUE(linkReasons("SP$ PreventDamage | Amount$ 3 | Random$ True | CardChoices$ Creature")
                    .contains("param:PreventDamage.Random"));
}

TEST(T8PlayerChoicesPieces2, ChangeZoneAnyNumberStaysManual)
{
    EXPECT_TRUE(linkReasons("SP$ ChangeZone | Origin$ Exile | Destination$ Hand | ChangeType$ Card.YouOwn | "
                            "AnyNumber$ True")
                    .contains("param:ChangeZone.AnyNumber"));
}

TEST(T8PlayerChoicesPieces2, ChooseNumberSecretlyByAnotherPlayerStaysManual)
{
    EXPECT_TRUE(faceReasons("A:SP$ ChooseNumber | Defined$ Opponent | Secretly$ True\n")
                    .contains("param:ChooseNumber.Secretly"));
}

TEST(T8PlayerChoicesPieces2, GenericChoiceSecretlyByAnotherPlayerStaysManual)
{
    EXPECT_TRUE(faceReasons("A:SP$ GenericChoice | Defined$ Opponent | Choices$ Good,Bad | Secretly$ True\n"
                            "SVar:Good:DB$ Draw | NumCards$ 1\n"
                            "SVar:Bad:DB$ Draw | NumCards$ 1\n")
                    .contains("param:GenericChoice.Secretly"));
}

TEST(T8PlayerChoicesPieces2, RandomCopiedCopyStaysManual)
{
    EXPECT_TRUE(faceReasons("A:SP$ CopyPermanent | Defined$ Self | RandomCopied$ True\n")
                    .contains("param:CopyPermanent.RandomCopied"));
}

TEST(T8PlayerChoicesPieces2, RandomCopiedPlayStaysManual)
{
    EXPECT_TRUE(faceReasons("A:SP$ Play | Valid$ Card | ValidZone$ Exile | RandomCopied$ True\n")
                    .contains("param:Play.RandomCopied"));
}
