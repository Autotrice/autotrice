/** @file train_t8_661_draft_mechanic_test.cpp
 *  @brief t8-661: a Draft followed by a chosen Discard (Key to the Archive, Thoughtsteal Sprites) is read: the Draft's
 *         pick is asked first and the discard pauses until the drafted card is in hand. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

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

namespace
{
// The Arms Scavenger / Kayla's Kindling shape: draft, exile it, until end of turn it may be played.
const char *kDraftExilePlay =
    "A:SP$ Draft | Spellbook$ Lightning Bolt,Counterspell | RememberDrafted$ True | SubAbility$ DBExile\n"
    "SVar:DBExile:DB$ ChangeZone | Origin$ Hand | Destination$ Exile | Defined$ Remembered | SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ Play | ExileOnMoved$ Exile | "
    "SubAbility$ DBCleanup\n"
    "SVar:Play:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | "
    "Description$ Until the end of the turn, you may play that card.\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True";
} // namespace

TEST(DraftRememberedPlay, DraftThenExileThenMayPlayThatCardIsRead)
{
    EXPECT_EQ(reasonsOf(kDraftExilePlay), QStringList{});
}

TEST(DraftRememberedPlay, TheEffectMustBeTheOnlyReaderAndWatchTheExile)
{
    QString text = QString::fromLatin1(kDraftExilePlay);
    // the effect remembers some other thing than the drafted card
    QString other = text;
    other.replace(QStringLiteral("RememberObjects$ RememberedCard"), QStringLiteral("RememberObjects$ Self"));
    EXPECT_FALSE(reasonsOf(other.toLatin1().constData()).isEmpty());
    // the move goes to the battlefield, then the effect reads a permanent not in exile
    QString toTable = text;
    toTable.replace(QStringLiteral("Destination$ Exile"), QStringLiteral("Destination$ Battlefield"));
    EXPECT_FALSE(reasonsOf(toTable.toLatin1().constData()).isEmpty());
}
