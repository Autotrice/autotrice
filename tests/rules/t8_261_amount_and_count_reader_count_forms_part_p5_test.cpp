// Count forms (part 5): the number of targeted players, the triggering spell's cost symbols, the Auras that
// were on a dying creature, the modes chosen for the triggering spell.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/count_expr.h>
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

const char *kMarauder =
    "Name:Marauder\nManaCost:6 B\nTypes:Creature Specter\nPT:4/2\n"
    "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | Execute$ TrigDiscard\n"
    "SVar:TrigDiscard:DB$ Discard | ValidTgts$ Opponent | NumCards$ 1 | RememberDiscarded$ True | Mode$ TgtChoose | "
    "TargetMin$ 0 | TargetMax$ MaxTgt | SubAbility$ DBDraw\n"
    "SVar:DBDraw:DB$ Draw | NumCards$ Y | Defined$ You | SubAbility$ DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:Y:TargetedPlayer$Amount/Minus.Remembered$Valid Card.cmcGE4\n"
    "SVar:MaxTgt:PlayerCountOpponents$Amount\n";
const char *kNamor = "Name:Namor\nManaCost:1 U U\nTypes:Creature Merfolk\nPT:2/4\n"
                     "T:Mode$ SpellCast | ValidCard$ Card.nonCreature+ManaCostPartialBlue | ValidActivatingPlayer$ You | "
                     "TriggerZones$ Battlefield | Execute$ TrigToken\n"
                     "SVar:TrigToken:DB$ Token | TokenAmount$ Y | TokenScript$ u_1_1_merfolk\n"
                     "SVar:Y:TriggeredCard$ChromaSource.Blue\n";
const char *kEidolon = "Name:Eidolon\nManaCost:B\nTypes:Enchantment Creature Spirit\nPT:1/2\n"
                       "T:Mode$ ChangesZone | ValidCard$ Creature.enchanted | Origin$ Battlefield | Destination$ "
                       "Graveyard | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                       "SVar:TrigDraw:DB$ Draw | Defined$ You | NumCards$ X\n"
                       "SVar:X:TriggeredCard$AttachedTo Aura.YouCtrl\n";
const char *kRiku = "Name:Riku\nManaCost:G U R\nTypes:Creature Human\nPT:3/3\n"
                    "T:Mode$ SpellCast | ValidActivatingPlayer$ You | ValidSA$ Spell.Modal | Execute$ TrigCharm | "
                    "TriggerZones$ Battlefield\n"
                    "SVar:TrigCharm:DB$ Charm | Choices$ DBToken | CharmNum$ X | MinCharmNum$ 0\n"
                    "SVar:DBToken:DB$ Token | TokenScript$ u_1_1_bird_flying\n"
                    "SVar:X:TriggeredSpellAbility$NumTimesChoseMode\n";
} // namespace

TEST(T8261CountFormsP5, TargetedPlayerAmountHasNoCountReason)
{
    const QStringList r = reasonsOf(kMarauder);
    EXPECT_FALSE(r.contains(QStringLiteral("count:TargetedPlayer"))) << r.join(",").toStdString();
}

TEST(T8261CountFormsP5, TriggeredCardChromaSourceHasNoCountReason)
{
    const QStringList r = reasonsOf(kNamor);
    EXPECT_FALSE(r.contains(QStringLiteral("count:TriggeredCard$ChromaSource"))) << r.join(",").toStdString();
}

TEST(T8261CountFormsP5, AttachedToAuraHasNoCountReason)
{
    const QStringList r = reasonsOf(kEidolon);
    EXPECT_FALSE(r.contains(QStringLiteral("count:TriggeredCard$AttachedTo Aura"))) << r.join(",").toStdString();
}

TEST(T8261CountFormsP5, NumTimesChoseModeHasNoCountReason)
{
    const QStringList r = reasonsOf(kRiku);
    EXPECT_FALSE(r.contains(QStringLiteral("count:TriggeredCard$NumTimesChoseMode"))) << r.join(",").toStdString();
}

TEST(T8261CountFormsP5, UnrecordedCountsReadAsUnknownAndChromaCountsSymbols)
{
    BoardView board;
    for (const char *form : {"TargetedPlayer$Amount", "TriggeredCard$AttachedTo Aura.YouCtrl",
                             "TriggeredSpellAbility$NumTimesChoseMode"}) {
        const CountExpr expr = CountExpr::parseAmount("X", {{"X", QString::fromLatin1(form)}});
        ASSERT_TRUE(expr.isSupported()) << form;
        EXPECT_EQ(expr.evaluate(board), std::nullopt) << form;
    }
    const CountExpr chroma = CountExpr::parseAmount("X", {{"X", "TriggeredCard$ChromaSource.Blue"}});
    ASSERT_TRUE(chroma.isSupported());
    EXPECT_EQ(chroma.evaluate(board), std::nullopt);
    CardFacts spell;
    spell.manaCostKnown = true;
    spell.manaCost = "2 U U";
    board.triggeredCard = spell;
    EXPECT_EQ(chroma.evaluate(board), 2);
}
