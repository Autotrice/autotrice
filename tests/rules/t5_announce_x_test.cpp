// t5a-announce-x: the cost-announce parameters (Announce$, AnnounceType$, XMin$/XMax$, XColor$) and the
// LockInText text marker. The server charges the cost and records the paid X (Count$xPaid); it never asks
// the player to announce anything, so one of these only blocks an effect when the effect reads a value
// the server can't work out. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

bool supported(const char *ability, const char *extra = "")
{
    return reasonsFor(ability, extra).isEmpty();
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}
} // namespace

TEST(AnnounceX, LockInTextIsATextMarker)
{
    // The line's text is printed elsewhere; the effect itself is unchanged.
    EXPECT_TRUE(supported("Draw | NumCards$ 1 | LockInText$ True"));
    EXPECT_TRUE(supported("GainLife | LifeAmount$ 2 | Defined$ You | LockInText$ True"));
    EXPECT_TRUE(
        supported("ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Creature | LockInText$ True"));
    // Any other value says nothing this marker means.
    EXPECT_TRUE(reasonsFor("Draw | NumCards$ 1 | LockInText$ False").contains(QStringLiteral("param:Draw.LockInText")));
}

TEST(AnnounceX, XColorOnlyRestrictsHowXIsPaid)
{
    EXPECT_TRUE(supported("DealDamage | ValidTgts$ Creature | NumDmg$ X | Cost$ X 1 B | XColor$ Black",
                          "SVar:X:Count$xPaid\n"));
    EXPECT_TRUE(
        supported("DamageAll | NumDmg$ X | Cost$ X | XColor$ Black | ValidCards$ Creature | ValidPlayers$ Player",
                  "SVar:X:Count$xPaid\n"));
    // It is no blanket amnesty: another unread parameter is still reported.
    const QStringList reasons =
        reasonsFor("DealDamage | ValidTgts$ Creature | NumDmg$ 1 | XColor$ Black | NoSuchParam$ 1");
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:DealDamage.NoSuchParam"))) << joined(reasons);
}

TEST(AnnounceX, XBoundsAreReadWhenTheServerCanCountThem)
{
    EXPECT_TRUE(supported("Draw | Cost$ X | NumCards$ X | XMax$ Cap",
                          "SVar:X:Count$xPaid\nSVar:Cap:Count$Valid Creature.YouCtrl\n"));
    EXPECT_TRUE(supported("Tap | ValidTgts$ Creature | Cost$ X | XMin$ 1 | TargetMax$ 1", "SVar:X:Count$xPaid\n"));
    // A bound the server cannot count keeps the link manual.
    const QStringList reasons = reasonsFor("Draw | Cost$ X | NumCards$ X | XMax$ Mystery", "SVar:X:Count$xPaid\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("expr:Draw.XMax"))) << joined(reasons);
}

TEST(AnnounceX, AnnounceXIsTheAmountTheCostCharged)
{
    EXPECT_TRUE(
        supported("DealDamage | ValidTgts$ Creature | NumDmg$ X | Cost$ X R | Announce$ X", "SVar:X:Count$xPaid\n"));
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Artifact.YouOwn+cmcLEX | "
                          "Cost$ X T | Announce$ X",
                          "SVar:X:Count$xPaid\n"));
    // X paid as life is recorded too.
    EXPECT_TRUE(supported("DealDamage | ValidTgts$ Creature | NumDmg$ X | Cost$ PayLife<X> | Announce$ X",
                          "SVar:X:Count$xPaid\n"));
    // X taken by a sacrifice of a card with mana value X is the card's mana value: the server records it (t8-377).
    EXPECT_TRUE(
        supported("DealDamage | ValidTgts$ Creature | NumDmg$ X | Cost$ 1 R Sac<1/Creature.cmcEQX> | Announce$ X",
                  "SVar:X:Count$xPaid\n"));
    // A sacrifice that does not fix X (two cards, or no cmcEQX) still leaves the announce unread.
    for (const char *cost : {"1 R Sac<2/Creature.cmcEQX>", "1 R Sac<1/Creature>"}) {
        const QStringList reasons = reasonsFor(
            (std::string("DealDamage | ValidTgts$ Creature | NumDmg$ X | Announce$ X | Cost$ ") + cost).c_str(),
            "SVar:X:Count$xPaid\n");
        EXPECT_TRUE(reasons.contains(QStringLiteral("param:DealDamage.Announce"))) << cost << joined(reasons);
    }
}

TEST(AnnounceX, SacrificeForXReadsTheCardsManaValue)
{
    // Nahiri's Sacrifice: X is the mana value of the artifact or creature sacrificed to pay.
    const QString text = QStringLiteral(
        "Name:Test\nManaCost:1 R\nTypes:Sorcery\nA:SP$ DealDamage | Cost$ 1 R Sac<1/Creature.cmcEQX;Artifact.cmcEQX/x> "
        "| "
        "Announce$ X | ValidTgts$ Creature | NumDmg$ X | TargetMin$ 0 | TargetMax$ MaxTgts | DividedAsYouChoose$ X\n"
        "SVar:MaxTgts:Count$Valid Creature\nSVar:X:Count$xPaid\n");
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_FALSE(support.abilities.isEmpty());
    EXPECT_TRUE(support.abilities.first().reasons.isEmpty()) << joined(support.abilities.first().reasons);
    // Blight<X> and a variable exile count are not recorded as X yet.
    EXPECT_FALSE(supported("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Creature | "
                           "Cost$ Blight<X> | Announce$ X",
                           "SVar:X:Count$xPaid\n"));
}

TEST(AnnounceX, ANamedAnnounceSVarMustHoldARealValue)
{
    // A count of the board is worked out when the spell resolves.
    EXPECT_TRUE(supported("DealDamage | ValidTgts$ Creature | NumDmg$ N | Announce$ N",
                          "SVar:N:Count$Valid Creature.YouCtrl\n"));
    // Number$0 is the placeholder the announce itself fills: the server has no announce, so it stays manual.
    const QStringList placeholder = reasonsFor("GainLife | LifeAmount$ N | Announce$ N", "SVar:N:Number$0\n");
    EXPECT_TRUE(placeholder.contains(QStringLiteral("param:GainLife.Announce"))) << joined(placeholder);
    // A list (Forge joins them with commas or semicolons) must have every name readable.
    const QStringList missing = reasonsFor("DealDamage | ValidTgts$ Creature | NumDmg$ 2 | Announce$ N,Missing",
                                           "SVar:N:Count$Valid Creature\n");
    EXPECT_TRUE(missing.contains(QStringLiteral("param:DealDamage.Announce"))) << joined(missing);
}

TEST(AnnounceX, AnnounceTypeNamesWhatIsAnnounced)
{
    // The announced player only caps the X the cost charged; the effect (draw one) does not read it.
    EXPECT_TRUE(supported("Draw | Cost$ X T | NumCards$ 1 | AnnounceType$ Opponent"));
    // A chosen number is the X the cost charged.
    EXPECT_TRUE(supported("DealDamage | ValidTgts$ Creature | NumDmg$ X | Cost$ X R | AnnounceType$ ChooseNumber",
                          "SVar:X:Count$xPaid\n"));
    // Without an X in the cost nothing recorded the chosen number.
    const QStringList noX = reasonsFor(
        "DealDamage | ValidTgts$ Creature | NumDmg$ X | Cost$ R | AnnounceType$ ChooseNumber", "SVar:X:Count$xPaid\n");
    EXPECT_TRUE(noX.contains(QStringLiteral("param:DealDamage.AnnounceType"))) << joined(noX);
    // A type announced for the effect is a choice the server cannot ask for while casting.
    const QStringList type =
        reasonsFor("ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature.YouCtrl+ChosenType | "
                   "AnnounceType$ CreatureType");
    EXPECT_TRUE(type.contains(QStringLiteral("param:ChangeZone.AnnounceType"))) << joined(type);
}

TEST(AnnounceX, TheSeamIsSharedAcrossApis)
{
    // The same keys stand on every effect link, not one API at a time.
    for (const char *ability : {
             "DealDamage | ValidTgts$ Creature | NumDmg$ X | Cost$ X | XColor$ Red",
             "DamageAll | NumDmg$ X | Cost$ X | XColor$ Red | ValidCards$ Creature",
             "Draw | NumCards$ 1 | LockInText$ True",
             "GainLife | LifeAmount$ 1 | Defined$ You | LockInText$ True",
             "Phases | ValidTgts$ Creature | Cost$ X | Announce$ X",
             "Destroy | ValidTgts$ Creature | Cost$ X | Announce$ X",
         }) {
        EXPECT_TRUE(supported(ability, "SVar:X:Count$xPaid\n"))
            << ability << ": " << joined(reasonsFor(ability, "SVar:X:Count$xPaid\n"));
    }
}
