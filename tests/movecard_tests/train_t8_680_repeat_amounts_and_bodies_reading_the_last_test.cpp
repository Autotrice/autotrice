// t8-680: RepeatEach amounts and bodies that read the previous pass.

#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr;

using namespace rules;

namespace
{
QStringList reasonsOfText(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}

const char *kPox = "Name:Test\nManaCost:2 B B\nTypes:Sorcery\n"
                   "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBLoseLife\n"
                   "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ X | Defined$ Player.IsRemembered | SubAbility$ DBDiscard\n"
                   "SVar:DBDiscard:DB$ Discard | NumCards$ Y | Defined$ Player.IsRemembered | Mode$ TgtChoose | "
                   "SubAbility$ DBSac\n"
                   "SVar:DBSac:DB$ Sacrifice | SacValid$ Permanent | Amount$ Z | Defined$ Player.IsRemembered\n"
                   "SVar:X:PlayerCountRemembered$LifeTotal/HalfDown\n"
                   "SVar:Y:PlayerCountRemembered$CardsInHand/HalfDown\n"
                   "SVar:Z:PlayerCountRemembered$Valid Permanent.RememberedPlayerCtrl/HalfDown\n";

const char *kOmen = "Name:Test\nManaCost:2 R\nTypes:Instant\n"
                    "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBSacEach\n"
                    "SVar:DBSacEach:DB$ Sacrifice | Defined$ Player.IsRemembered | Amount$ OppX | "
                    "SacValid$ Plains,Permanent.White\n"
                    "SVar:OppX:Count$Valid Permanent.White+RememberedPlayerCtrl\n";

const char *kFraying = "Name:Test\nManaCost:3 B B\nTypes:Sorcery\n"
                       "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBLoseLife\n"
                       "SVar:DBLoseLife:DB$ LoseLife | LifeAmount$ A | Defined$ Player.IsRemembered | SubAbility$ DBDiscard\n"
                       "SVar:DBDiscard:DB$ Discard | NumCards$ C | Defined$ Player.IsRemembered | Mode$ TgtChoose | "
                       "SubAbility$ DBCreature\n"
                       "SVar:DBCreature:DB$ Sacrifice | SacValid$ Creature | Amount$ E | Defined$ Player.IsRemembered\n"
                       "SVar:A:PlayerCountRemembered$LifeTotal/HalfUp\n"
                       "SVar:C:PlayerCountRemembered$CardsInHand/HalfUp\n"
                       "SVar:E:PlayerCountRemembered$Valid Creature.RememberedPlayerCtrl/HalfUp\n";

const char *kEzuri = "Name:Test\nManaCost:4 G G\nTypes:Sorcery\n"
                     "A:SP$ RepeatEach | RepeatCards$ Creature.OppCtrl | ChooseOrder$ True | UseImprinted$ True | "
                     "RepeatSubAbility$ DBToken | ChangeZoneTable$ True\n"
                     "SVar:DBToken:DB$ Token | TokenScript$ g_4_4_phyrexian_beast | TokenOwner$ You | "
                     "RememberTokens$ True | SubAbility$ DBFight\n"
                     "SVar:DBFight:DB$ Fight | Defined$ Imprinted & Remembered | SubAbility$ DBCleanup\n"
                     "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kKamahl = "Name:Test\nManaCost:3 G\nTypes:Sorcery\n"
                      "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBChoose | SubAbility$ DBRepeatToken\n"
                      "SVar:DBChoose:DB$ Reveal | Defined$ Player.IsRemembered | AnyNumber$ True | "
                      "RevealValid$ Creature | RememberRevealed$ True\n"
                      "SVar:DBRepeatToken:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBToken | "
                      "SubAbility$ DBCleanup | ChangeZoneTable$ True\n"
                      "SVar:DBToken:DB$ Token | TokenAmount$ X | TokenScript$ g_2_2_bear | TokenOwner$ Player.IsRemembered\n"
                      "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                      "SVar:X:Count$ValidHand Card.IsRemembered+RememberedPlayerCtrl\n";
} // namespace

// Pox Plague / Fraying Omnipotence / Omen of Fire's sacrifice loop: the Sacrifice amount counts the pass player's own
// permanents, which the pass's own earlier links (life loss, discard) do not change.
TEST(T8680Repeat, HalfYourPermanentsSacrificeLoopsAreRead)
{
    EXPECT_EQ(reasonsOfText(kPox), QStringList{});
    EXPECT_EQ(reasonsOfText(kFraying), QStringList{});
    EXPECT_EQ(reasonsOfText(kOmen), QStringList{});
}

TEST(T8680Repeat, SacrificeAmountStaysManualWhenAnEarlierLinkChangesTheBoard)
{
    QString text = QString::fromLatin1(kPox);
    text.replace(QStringLiteral("DB$ Discard | NumCards$ Y | Defined$ Player.IsRemembered | Mode$ TgtChoose"),
                 QStringLiteral("DB$ Destroy | Defined$ Player.IsRemembered"));
    EXPECT_FALSE(reasonsOfText(text).isEmpty());
}

// Still manual: these need resolver work (a per-pass Fight partner, a remembered-card count, a per-type pass list).
TEST(T8680Repeat, FormsTheResolverCannotRunYetStayManual)
{
    EXPECT_TRUE(reasonsOfText(kEzuri).contains("repeat:Fight.Defined"));
    EXPECT_TRUE(reasonsOfText(kKamahl).contains("repeat:Token.TokenAmount.expr"));
}
