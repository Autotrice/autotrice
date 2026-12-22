// t8-135: player property filters (controls an Island, more lands, at most 3 lands, corrupted, enchanted by,
// not the card's owner, active player, lowest life). One test per coverage reason this slice is measured on.
// Scripts are made-up cards in Forge's syntax; no card names are branched on.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/target_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{

QStringList linkReasons(const QString &link, const QMap<QString, QString> *svars = nullptr)
{
    return checkAbilityLink(ScriptAbility::parse(link), false, svars);
}

/// Every reason one made-up face raises, comma joined: the abilities' own and the static/replacement vetoes.
QStringList faceReasons(const QString &body)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + body;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

// `OwnedBy Player.Active` (Glyph of Reincarnation's ChooseCard): the owner is the player whose turn it is.
TEST(T8_135PlayerProps, OwnedByActivePlayerIsRead)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.OwnedBy Player.Active"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(",").toStdString();
    EXPECT_EQ(PlayerSpec::parse(QStringLiteral("Player.Active")).kind, PlayerSpec::Kind::ActivePlayer);
}

// `Affected$ Land.Basic+ControllerControlsLand_LE3` (Sheltering Prayers): the controller controls at most 3 lands.
TEST(T8_135PlayerProps, ControllerControlsLandAtMostThreeIsRead)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Land.Basic+ControllerControlsLand_LE3"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(",").toStdString();
}

// `ControlledBy Opponent.IsCorrupted` (a card of a corrupted opponent): the controller has three poison counters.
TEST(T8_135PlayerProps, ControlledByCorruptedOpponentIsRead)
{
    const ValidSelector sel = ValidSelector::parse(QStringLiteral("Creature.ControlledBy Opponent.IsCorrupted"));
    EXPECT_TRUE(sel.isSupported()) << sel.unsupported.join(",").toStdString();
}

// `ValidTgts$ Player.!CardOwner` (Crown of Doom's GainControl): target player other than the source's owner.
TEST(T8_135PlayerProps, TargetPlayerNotCardOwnerIsRead)
{
    const TargetSpec spec = TargetSpec::parse(QStringLiteral("Player.!CardOwner"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.notCardOwner);
    EXPECT_EQ(spec.players, TargetSpec::Any);
    EXPECT_TRUE(linkReasons(QStringLiteral("AB$ GainControl | Cost$ 2 | Defined$ Self | "
                                           "ValidTgts$ Player.!CardOwner | PlayerTurn$ True"))
                    .isEmpty());
}

// `ValidTgts$ Player.!EnchantedBy` (Curse of Surveillance's Draw): target player other than the enchanted one.
TEST(T8_135PlayerProps, TargetPlayerNotEnchantedByIsRead)
{
    const TargetSpec spec = TargetSpec::parse(QStringLiteral("Player.!EnchantedBy"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.notEnchantedBy);
    EXPECT_EQ(spec.players, TargetSpec::Any);
    EXPECT_TRUE(linkReasons(QStringLiteral("SP$ Draw | ValidTgts$ Player.!EnchantedBy | TargetMin$ 0 | "
                                           "TargetMax$ 1 | NumCards$ 1"))
                    .isEmpty());
}

// `ChoosePlayer | Choices$ Player.Opponent+!EnchantedBy` (Maddening Hex): an opponent not enchanted by the source.
TEST(T8_135PlayerProps, ChoosePlayerChoicesOpponentNotEnchantedByIsRead)
{
    const PlayerSpec spec = PlayerSpec::parse(QStringLiteral("Player.Opponent+!EnchantedBy"));
    EXPECT_EQ(spec.kind, PlayerSpec::Kind::EnchantedPlayer);
    EXPECT_TRUE(spec.negated);
    EXPECT_EQ(spec.base, PlayerSpec::Kind::Opponents);
    EXPECT_TRUE(linkReasons(QStringLiteral("DB$ ChoosePlayer | Defined$ You | "
                                           "Choices$ Player.Opponent+!EnchantedBy"))
                    .isEmpty());
}

// The static line of Sheltering Prayers: the whole affected selector is read.
TEST(T8_135PlayerProps, ShelteringPrayersStaticIsRead)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "S:Mode$ Continuous | Affected$ Land.Basic+ControllerControlsLand_LE3 | AddKeyword$ Shroud"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}
