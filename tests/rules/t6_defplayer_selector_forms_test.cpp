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
// resolves; only the generic Defined$ reader refused it when it named the chosen player with the caster.
// Shapes: Infernal Offering (Sacrifice), Intellectual Offering (Draw).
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

// A player property followed by a count: the server scans the board anyway, so `controlsCreature.<sel>_GE1`,
// `controlsPermanent.<sel>_EQ0` and `HasCardsInHand_Card_EQ0` are the same scan with a comparison. Shapes: Disorder
// (White_GE1), Shatter the Sky (powerGE4_GE1), Thornbow Archer (controlsElf_EQ0), Tinybones (HasCardsInHand_Card_EQ0).
TEST(DefplayerSelectorFormsTest, CountedPlayerProperties)
{
    const PlayerSpec disorder = PlayerSpec::parse(QStringLiteral("Player.controlsCreature.White_GE1"));
    EXPECT_EQ(disorder.kind, PlayerSpec::Kind::ControlsCreature);
    EXPECT_EQ(disorder.countCompare, PlayerSpec::CountCompare::AtLeast);
    EXPECT_EQ(disorder.countAmount, 1);
    EXPECT_TRUE(disorder.selector.isSupported());

    const PlayerSpec shatter = PlayerSpec::parse(QStringLiteral("Player.controlsCreature.powerGE4_GE1"));
    EXPECT_EQ(shatter.kind, PlayerSpec::Kind::ControlsCreature);
    EXPECT_TRUE(shatter.selector.isSupported());

    const PlayerSpec elf = PlayerSpec::parse(QStringLiteral("Player.Opponent+controlsElf_EQ0"));
    EXPECT_EQ(elf.kind, PlayerSpec::Kind::ControlsPermanent);
    EXPECT_EQ(elf.countCompare, PlayerSpec::CountCompare::Exactly);
    EXPECT_EQ(elf.countAmount, 0);

    const PlayerSpec hand = PlayerSpec::parse(QStringLiteral("Player.Opponent+HasCardsInHand_Card_EQ0"));
    EXPECT_EQ(hand.kind, PlayerSpec::Kind::HandCount);
    EXPECT_EQ(hand.countCompare, PlayerSpec::CountCompare::Exactly);

    // `controlsCreature_EQX` names the players with the fewest creatures (Gor Muldrak).
    const PlayerSpec fewest = PlayerSpec::parse(QStringLiteral("Player.controlsCreature_EQX"));
    EXPECT_EQ(fewest.kind, PlayerSpec::Kind::MostOfType);
    EXPECT_TRUE(fewest.fewest);

    // Any other `_EQX` needs the SVar's value, which the parser cannot see: it stays unsupported.
    EXPECT_EQ(kindOf("Player.controlsElf_EQX"), PlayerSpec::Kind::Unsupported);

    const QString disorderLine =
        spell("DamageAll | ValidCards$ Creature.White | ValidPlayers$ Player.controlsCreature.White_GE1 | NumDmg$ 2");
    EXPECT_TRUE(supported(disorderLine)) << reasonsOf(disorderLine).join(", ").toStdString();

    const QString shatterLine = spell("Draw | Defined$ Player.controlsCreature.powerGE4_GE1");
    EXPECT_TRUE(supported(shatterLine)) << reasonsOf(shatterLine).join(", ").toStdString();

    const QString thornbow = spell("LoseLife | Defined$ Player.Opponent+controlsElf_EQ0 | LifeAmount$ 1");
    EXPECT_TRUE(supported(thornbow)) << reasonsOf(thornbow).join(", ").toStdString();

    const QString tinybones = spell("LoseLife | Defined$ Player.Opponent+HasCardsInHand_Card_EQ0 | LifeAmount$ 10");
    EXPECT_TRUE(supported(tinybones)) << reasonsOf(tinybones).join(", ").toStdString();
}

// The player(s) with the most of something: `withMostType<Type>` (also the `Only` spelling, a unique maximum) and
// `withMostCardsInHand`. Shapes: No Witnesses, Tectonic Hellion, Sokenzan Renegade, Wild Mammoth, Thoughtbound Primoc.
TEST(DefplayerSelectorFormsTest, MostOfATypePlayerWords)
{
    EXPECT_EQ(kindOf("Player.withMostTypeCreature"), PlayerSpec::Kind::MostOfType);
    EXPECT_EQ(kindOf("Player.withMostTypeLand"), PlayerSpec::Kind::MostOfType);
    EXPECT_EQ(kindOf("Player.withMostTypeCreatureOnly"), PlayerSpec::Kind::MostOfType);
    EXPECT_EQ(kindOf("Player.Opponent+withMostTypeLand"), PlayerSpec::Kind::MostOfType);
    EXPECT_EQ(kindOf("Player.withMostCardsInHand"), PlayerSpec::Kind::MostCardsInHand);
    EXPECT_TRUE(PlayerSpec::parse(QStringLiteral("Player.withMostTypeCreatureOnly")).uniqueOnly);
    EXPECT_FALSE(PlayerSpec::parse(QStringLiteral("Player.withMostTypeCreature")).uniqueOnly);

    const QString witness = spell("Investigate | Num$ 1 | Defined$ Player.withMostTypeCreature");
    EXPECT_TRUE(supported(witness)) << reasonsOf(witness).join(", ").toStdString();
    // fixed_tokens_handler makes the tokens for every tied player; the `Only` spelling stays manual.
    const QString onlyWitness = spell("Investigate | Num$ 1 | Defined$ Player.withMostTypeCreatureOnly");
    EXPECT_TRUE(reasonsOf(onlyWitness).contains(QStringLiteral("defined:Investigate.Player.withMostTypeCreatureOnly")))
        << reasonsOf(onlyWitness).join(", ").toStdString();

    const QString tectonic = spell("Sacrifice | Amount$ 2 | SacValid$ Land | Defined$ Player.withMostTypeLand");
    EXPECT_TRUE(supported(tectonic)) << reasonsOf(tectonic).join(", ").toStdString();

    const QString sokenzan = spell("GainControl | Defined$ Self | NewController$ Player.withMostCardsInHand");
    EXPECT_TRUE(supported(sokenzan)) << reasonsOf(sokenzan).join(", ").toStdString();

    const QString mammoth = spell("GainControl | Defined$ Self | NewController$ Player.withMostTypeCreatureOnly");
    EXPECT_TRUE(supported(mammoth)) << reasonsOf(mammoth).join(", ").toStdString();

    const QString primoc = spell("GainControl | Defined$ Self | NewController$ Player.withMostTypeWizardOnly");
    EXPECT_TRUE(supported(primoc)) << reasonsOf(primoc).join(", ").toStdString();

    // A type filter the selector parser can't read keeps the whole form unsupported.
    EXPECT_EQ(kindOf("Player.withMostTypeCreature.fooBar"), PlayerSpec::Kind::Unsupported);
}

// `Player.lifeEQ<N>`: every player whose life total is exactly N. Shape: Triskaidekaphobia.
TEST(DefplayerSelectorFormsTest, LifeEqualsPlayerWord)
{
    const PlayerSpec spec = PlayerSpec::parse(QStringLiteral("Player.lifeEQ13"));
    EXPECT_EQ(spec.kind, PlayerSpec::Kind::LifeEquals);
    EXPECT_EQ(spec.amount, 13);
    // `lifeEQX` stays the highest life total: the SVar is what names X, which the parser can't see.
    EXPECT_EQ(kindOf("Player.lifeEQX"), PlayerSpec::Kind::HighestLife);
    EXPECT_EQ(kindOf("Player.lifeEQNoNumber"), PlayerSpec::Kind::Unsupported);

    const QString triska = spell("LosesGame | Defined$ Player.lifeEQ13");
    EXPECT_TRUE(supported(triska)) << reasonsOf(triska).join(", ").toStdString();
}

// A mass control change hands every taken permanent to one player: the chosen player of an earlier ChoosePlayer is
// one. Shape: Rohgahh of Kher Keep.
TEST(DefplayerSelectorFormsTest, MassGainControlReadsOnePlayerForm)
{
    const QString rohgahh = spell("ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBGain",
                                  "SVar:DBGain:DB$ GainControl | NewController$ Player.Chosen | AllValid$ Card.Self\n");
    EXPECT_TRUE(supported(rohgahh)) << reasonsOf(rohgahh).join(", ").toStdString();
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
