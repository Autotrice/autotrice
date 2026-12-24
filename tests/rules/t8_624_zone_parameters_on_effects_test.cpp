// t8-624: zone parameters on effects. Scripts are made-up cards in the shape of the Forge ones.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *line, const char *extra)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Wall\nPT:0/3\nA:") +
                         QString::fromLatin1(line) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    if (s.abilities.size() != 1) {
        return {QStringLiteral("no-ability")};
    }
    return s.abilities[0].reasons;
}
const char *kCanAttack = "SVar:CanAttack:Mode$ CanAttackDefender | ValidCard$ Card.EffectSource | Description$ x\n";
} // namespace

TEST(T8_624EffectAtEot, ExileSacrificeAndDestroyOfTheSourceAreRead)
{
    for (const char *word : {"Exile", "Sacrifice", "Destroy"}) {
        const QString line =
            QStringLiteral("AB$ Effect | Cost$ 0 | StaticAbilities$ CanAttack | AtEOT$ ") + QString::fromLatin1(word);
        EXPECT_TRUE(reasonsOf(line.toLatin1().constData(), kCanAttack).isEmpty()) << word;
    }
}

TEST(T8_624EffectAtEot, CombatAndUnknownFormsStayManual)
{
    for (const char *word : {"ExileCombat", "YourSacrifice", "Nonsense"}) {
        const QString line =
            QStringLiteral("AB$ Effect | Cost$ 0 | StaticAbilities$ CanAttack | AtEOT$ ") + QString::fromLatin1(word);
        EXPECT_TRUE(reasonsOf(line.toLatin1().constData(), kCanAttack).contains(QStringLiteral("param:Effect.AtEOT")))
            << word;
    }
}
