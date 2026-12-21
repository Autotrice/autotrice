// t6-defplayer-selector-forms: the second pass over Player.<property> player words. The first pass read the plain
// property forms; these are the shapes it still refused: a chosen player inside an effect's own Defined$ reader, a
// count or type filter on a player property, and the property words ValidSelector reads inside them.
// Fixtures are made-up cards written in Forge's script syntax (the shapes are copied from the real cards named in
// each test).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
FaceSupport supportOf(const QString &text)
{
    const CardScript script = CardScript::parse(text);
    return script.faces.isEmpty() ? FaceSupport() : checkSupport(script.faces.first());
}

QStringList reasonsOf(const QString &text)
{
    const FaceSupport support = supportOf(text);
    return support.abilities.isEmpty() ? QStringList{QStringLiteral("<no ability>")}
                                       : support.abilities.first().reasons;
}

bool supported(const QString &text)
{
    const FaceSupport support = supportOf(text);
    return support.abilities.size() == 1 && support.abilities.first().supported;
}

QString spell(const QString &ability, const QString &tail = {})
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + ability + QLatin1Char('\n') + tail;
}

PlayerSpec::Kind kindOf(const char *form)
{
    return PlayerSpec::parse(QString::fromLatin1(form)).kind;
}
} // namespace

// The chosen player an earlier ChoosePlayer link picked is a player every effect's Defined$ reader already
// resolves; only the per-API readers that judged the value themselves refused it. Shapes: Gluntch, the Bestower
// (PutCounter), Infernal Offering (Sacrifice), Intellectual Offering (Draw).
TEST(DefplayerSelectorFormsTest, ChosenPlayerReadsInsideEveryEffectThatResolvesIt)
{
    const QString choose =
        QStringLiteral("A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBNext\n");

    const QString draw = choose + QStringLiteral("SVar:DBNext:DB$ Draw | Defined$ .Chosen,You | NumCards$ 3\n");
    EXPECT_TRUE(supported(draw)) << reasonsOf(draw).join(", ").toStdString();

    const QString sacrifice =
        choose + QStringLiteral("SVar:DBNext:DB$ Sacrifice | Defined$ .Chosen,You | SacValid$ Creature\n");
    EXPECT_TRUE(supported(sacrifice)) << reasonsOf(sacrifice).join(", ").toStdString();

    // Without a ChoosePlayer in the chain nobody is chosen: the line stays manual.
    EXPECT_FALSE(supported(spell("Draw | Defined$ .Chosen,You | NumCards$ 1")));
}

// A combat property inside the board scan: `controlsCreature.attacking <player>`. Curse of Vitality reads it with
// the enchanted player as the attacked player, for both a GainLife and a TokenOwner.
TEST(DefplayerSelectorFormsTest, AttackingPlayerInsideAControlsScan)
{
    const PlayerSpec spec =
        PlayerSpec::parse(QStringLiteral("Player.Opponent+controlsCreature.attacking Player.EnchantedBy"));
    EXPECT_EQ(spec.kind, PlayerSpec::Kind::ControlsCreature);
    EXPECT_TRUE(spec.selector.isSupported());

    const QString gain =
        spell("GainLife | Defined$ Player.Opponent+controlsCreature.attacking Player.EnchantedBy | LifeAmount$ 2");
    EXPECT_TRUE(supported(gain)) << reasonsOf(gain).join(", ").toStdString();

    const QString token =
        spell("Token | TokenScript$ c_1_1_soldier | TokenOwner$ Player.Opponent+controlsCreature.attacking "
              "Player.EnchantedBy");
    EXPECT_TRUE(supported(token)) << reasonsOf(token).join(", ").toStdString();
}

// A named permanent inside the board scan: `controlsPermanent.named<name>`. Shape: Bonder's Ornament.
TEST(DefplayerSelectorFormsTest, NamedPermanentInsideAControlsScan)
{
    const ValidSelector direct = ValidSelector::parse(QStringLiteral("namedBonder's Ornament"));
    EXPECT_TRUE(direct.isSupported()) << direct.unsupported.join(", ").toStdString();
    const PlayerSpec spec = PlayerSpec::parse(QStringLiteral("Player.controlsPermanent.namedBonder's Ornament"));
    EXPECT_EQ(spec.kind, PlayerSpec::Kind::ControlsPermanent);
    EXPECT_TRUE(spec.selector.isSupported()) << spec.selector.unsupported.join(", ").toStdString();

    const QString bonders = spell("Draw | Defined$ Player.controlsPermanent.namedBonder's Ornament");
    EXPECT_TRUE(supported(bonders)) << reasonsOf(bonders).join(", ").toStdString();
}
