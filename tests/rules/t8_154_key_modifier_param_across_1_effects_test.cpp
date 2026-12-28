// RollDice `Modifier$` naming an SVar whose count reads the chain's target / remembered cards / hand.
// Scripts are trimmed copies of the four cards this slice measures.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/dice_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *script)
{
    const FaceSupport s = checkSupport(CardScript::parse(QString::fromLatin1(script)).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out << a.reasons;
    }
    return out;
}

const char *kDeck = "Name:Deck\nManaCost:4\nTypes:Artifact\n"
                    "A:AB$ RollDice | Cost$ 2 T | Sides$ 20 | Modifier$ CardsInHand | ResultSubAbilities$ "
                    "Else:DBA,1-9:DBB\n"
                    "SVar:DBA:DB$ GainLife | LifeAmount$ 2\nSVar:DBB:DB$ GainLife | LifeAmount$ 1\n"
                    "SVar:CardsInHand:Count$ValidHand Card.YouOwn/Negative\n";
const char *kGale = "Name:Gale\nManaCost:3 U U\nTypes:Instant\n"
                    "A:SP$ ChangeZone | ValidTgts$ Card | TargetType$ Spell | TgtZone$ Stack | Origin$ Stack | "
                    "Destination$ Exile | RememberChanged$ True | SubAbility$ DBRoll\n"
                    "SVar:DBRoll:DB$ RollDice | Sides$ 20 | Modifier$ Y | ResultSubAbilities$ 1-14:DBA,Else:DBB\n"
                    "SVar:DBA:DB$ GainLife | LifeAmount$ 2\nSVar:DBB:DB$ GainLife | LifeAmount$ 1\n"
                    "SVar:Y:SpellTargeted$CardManaCostLKI\n";
const char *kSong = "Name:Song\nManaCost:3 U\nTypes:Sorcery\n"
                    "A:SP$ TargetOnly | ValidTgts$ Permanent.YouCtrl | TgtZone$ Graveyard | TargetMin$ 0 | "
                    "TargetMax$ 2 | SubAbility$ DBRollDice\n"
                    "SVar:DBRollDice:DB$ RollDice | Defined$ You | Sides$ 20 | Modifier$ X | "
                    "ResultSubAbilities$ 1-14:DBA,Else:DBB\n"
                    "SVar:DBA:DB$ GainLife | LifeAmount$ 2\nSVar:DBB:DB$ GainLife | LifeAmount$ 1\n"
                    "SVar:X:Targeted$CardManaCost\n";
const char *kDanse = "Name:Danse\nManaCost:3 B B\nTypes:Sorcery\n"
                     "A:SP$ Sacrifice | SacValid$ Creature.!token | Defined$ Player | RememberSacrificed$ True | "
                     "SubAbility$ RollD20\n"
                     "SVar:RollD20:DB$ RollDice | Sides$ 20 | Modifier$ Y | ResultSubAbilities$ 1-14:DBA,Else:DBB\n"
                     "SVar:DBA:DB$ GainLife | LifeAmount$ 2\nSVar:DBB:DB$ GainLife | LifeAmount$ 1\n"
                     "SVar:Y:RememberedLKI$Valid Card.YouCtrl$CardToughness\n";
} // namespace

TEST(T8154RollModifier, NegativeHandCountParses)
{
    const QStringList r = reasonsOf(kDeck);
    EXPECT_TRUE(r.isEmpty()) << r.join(",").toStdString();
}

TEST(T8154RollModifier, SpellTargetedManaValueStaysManual)
{
    // Rolled before the targets / remembered cards are read: stays manual.
    EXPECT_FALSE(reasonsOf(kGale).isEmpty());
}

TEST(T8154RollModifier, TargetedManaValueStaysManual)
{
    // Rolled before the targets / remembered cards are read: stays manual.
    EXPECT_FALSE(reasonsOf(kSong).isEmpty());
}

TEST(T8154RollModifier, RememberedLkiToughnessStaysManual)
{
    // Rolled before the targets / remembered cards are read: stays manual.
    EXPECT_FALSE(reasonsOf(kDanse).isEmpty());
}

TEST(T8154RollModifier, UnreadableCountStaysManual)
{
    const QMap<QString, QString> svars = {{"Y", "Count$Nonsense"}};
    const DiceSpec s = DiceSpec::parse(ScriptAbility::parse("DB$ RollDice | Modifier$ Y"), &svars);
    EXPECT_FALSE(s.reasons.isEmpty());
}

TEST(T8154RollModifier, RememberedValidSelectorFiltersTheList)
{
    const QMap<QString, QString> svars = {{"Y", "RememberedLKI$Valid Card.YouCtrl$CardToughness"}};
    const CountExpr expr = CountExpr::parseAmount("Y", svars);
    EXPECT_TRUE(expr.isSupported());
}
