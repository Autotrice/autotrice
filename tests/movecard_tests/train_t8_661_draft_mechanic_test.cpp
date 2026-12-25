/** @file train_t8_661_draft_mechanic_test.cpp
 *  @brief t8-661: a Draft followed by a chosen Discard (Key to the Archive, Thoughtsteal Sprites) is read: the Draft's
 *         pick is asked first and the discard pauses until the drafted card is in hand. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
QStringList reasonsOf(const char *chain)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:2\nTypes:Artifact\n") + QString::fromLatin1(chain) + QLatin1Char('\n');
    const rules::FaceSupport s = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList all;
    for (const rules::AbilitySupport &a : s.abilities) {
        all += a.reasons;
    }
    return all;
}

const char *kBook = "Spellbook$ Lightning Bolt,Counterspell,Doom Blade";
} // namespace

TEST(DraftThenDiscard, DiscardWithDefinedYouAfterADraftIsRead)
{
    const QByteArray chain = QByteArray("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ "
                                        "Card.Self | Execute$ TrigDraft\nSVar:TrigDraft:DB$ Draft | ") +
                             kBook +
                             " | SubAbility$ DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ You | Mode$ "
                             "TgtChoose | NumCards$ 1";
    EXPECT_EQ(reasonsOf(chain.constData()), QStringList{});
}

TEST(DraftThenDiscard, DiscardWithNoDefinedAfterADraftIsRead)
{
    const QByteArray chain = QByteArray("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ "
                                        "Card.Self | Execute$ TrigDraft\nSVar:TrigDraft:DB$ Draft | ") +
                             kBook + " | SubAbility$ DBDiscard\nSVar:DBDiscard:DB$ Discard | Mode$ TgtChoose";
    EXPECT_EQ(reasonsOf(chain.constData()), QStringList{});
}

TEST(DraftThenDiscard, AnOptionalDiscardStaysManual)
{
    const QByteArray chain = QByteArray("T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ "
                                        "Card.Self | Execute$ TrigDraft\nSVar:TrigDraft:DB$ Draft | ") +
                             kBook +
                             " | SubAbility$ DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ You | Mode$ "
                             "TgtChoose | Optional$ True";
    EXPECT_FALSE(reasonsOf(chain.constData()).isEmpty());
}
