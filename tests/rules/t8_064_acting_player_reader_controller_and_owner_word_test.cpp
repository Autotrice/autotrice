// t8-064: the shared acting-player reader for controller and owner words. Player-valued keys go through
// PlayerSpec, so a new controller/owner form is added once instead of per effect. These scripts are made-up
// cards in Forge's syntax; no card names are branched on.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

/// Every reason one made-up face raises, comma-free list: the abilities' own and the static/replacement vetoes.
QStringList faceReasons(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons;
}

QString joined(const QStringList &reasons)
{
    return reasons.join(QLatin1Char(','));
}

PlayerSpec::Kind kindOf(const char *word)
{
    return PlayerSpec::parse(QString::fromLatin1(word)).kind;
}

} // namespace

TEST(T8ActingPlayerReader, PlayerSpecReadsControllerAndOwnerWords)
{
    // The controller of the card the effect is on is the source controller (a spell: its caster).
    EXPECT_EQ(kindOf("CardController"), PlayerSpec::Kind::SourceController);
    EXPECT_EQ(kindOf("Player.CardController"), PlayerSpec::Kind::SourceController);
    // The cards the source imprinted.
    EXPECT_EQ(kindOf("ImprintedController"), PlayerSpec::Kind::ImprintedController);
    EXPECT_EQ(kindOf("ImprintedOwner"), PlayerSpec::Kind::ImprintedOwner);
    // The card an earlier ChooseCard picked.
    EXPECT_EQ(kindOf("ChosenCardController"), PlayerSpec::Kind::ChosenCardController);
    // The parent link's target, read as a controller.
    EXPECT_EQ(kindOf("ParentTargetedController"), PlayerSpec::Kind::ParentTargetedController);
    // The card that granted a granted ability.
    EXPECT_EQ(kindOf("OriginalHostController"), PlayerSpec::Kind::OriginalHostController);
    // An unknown word is still Unsupported: the reader never widens to every player.
    EXPECT_EQ(kindOf("NonsenseController"), PlayerSpec::Kind::Unsupported);
}

TEST(T8ActingPlayerReader, ParentTargetedControllerFollowsALoneParentTarget)
{
    // A card target: the parent's controller is read.
    EXPECT_EQ(joined(faceReasons("A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBDraw\n"
                                 "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Defined$ ParentTargetedController\n")),
              QString());
    // A player target: the targeted player itself.
    EXPECT_EQ(joined(faceReasons("A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBDraw\n"
                                 "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Defined$ ParentTargetedController\n")),
              QString());
    // Beside the link's own ValidTgts the parent is no longer the latest target.
    EXPECT_TRUE(faceReasons("A:SP$ Draw | ValidTgts$ Player | NumCards$ 1 | Defined$ ParentTargetedController\n")
                    .contains(QStringLiteral("defined:Draw.ParentTargetedController")));
    // Several parent targets name several controllers.
    EXPECT_TRUE(faceReasons("A:SP$ Draw | ValidTgts$ Player | TargetMax$ 2 | SubAbility$ DBDraw\n"
                            "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Defined$ ParentTargetedController\n")
                    .contains(QStringLiteral("defined:Draw.ParentTargetedController")));
    // No parent at all.
    EXPECT_TRUE(faceReasons("A:SP$ Draw | NumCards$ 1 | Defined$ ParentTargetedController\n")
                    .contains(QStringLiteral("defined:Draw.ParentTargetedController")));
}

TEST(T8ActingPlayerReader, ImprintedControllerNeedsAnImprintProducer)
{
    // An earlier link of the chain imprints: the imprinted cards' controller (or owner) is named.
    EXPECT_EQ(joined(faceReasons("A:SP$ Mill | NumCards$ 1 | Imprint$ True | SubAbility$ DBLose\n"
                                 "SVar:DBLose:DB$ LoseLife | Defined$ ImprintedController | LifeAmount$ 2\n")),
              QString());
    EXPECT_EQ(joined(faceReasons("A:SP$ Mill | NumCards$ 1 | Imprint$ True | SubAbility$ DBGain\n"
                                 "SVar:DBGain:DB$ GainLife | Defined$ ImprintedOwner | LifeAmount$ 1\n")),
              QString());
    // With nothing imprinted there is nobody to name.
    EXPECT_TRUE(faceReasons("A:SP$ LoseLife | Defined$ ImprintedController | LifeAmount$ 2\n")
                    .contains(QStringLiteral("defined:LoseLife.ImprintedController-without-producer")));
}

TEST(T8ActingPlayerReader, ChosenCardControllerNeedsAChooseCard)
{
    EXPECT_EQ(joined(faceReasons("A:SP$ ChooseCard | Choices$ Creature | AtRandom$ True | SubAbility$ DBGain\n"
                                 "SVar:DBGain:DB$ GainLife | Defined$ ChosenCardController | LifeAmount$ 1\n")),
              QString());
    EXPECT_TRUE(faceReasons("A:SP$ GainLife | Defined$ ChosenCardController | LifeAmount$ 1\n")
                    .contains(QStringLiteral("defined:GainLife.ChosenCardController-without-producer")));
}

TEST(T8ActingPlayerReader, TargetKeysNeedTheirPlayerProducer)
{
    // TargetingPlayer$ reads the same player table, so an imprinted/chosen card word needs the producer there too.
    EXPECT_TRUE(faceReasons("A:SP$ Tap | ValidTgts$ Creature | TargetingPlayer$ ImprintedController\n")
                    .contains(QStringLiteral("param:Tap.TargetingPlayer-without-producer")));
    EXPECT_EQ(joined(faceReasons("A:SP$ Mill | NumCards$ 1 | Imprint$ True | SubAbility$ DBTap\n"
                                 "SVar:DBTap:DB$ Tap | ValidTgts$ Creature | TargetingPlayer$ ImprintedController\n")),
              QString());
    EXPECT_TRUE(
        faceReasons("A:SP$ Destroy | ValidTgts$ Creature | TargetsWithDefinedController$ ChosenCardController\n")
            .contains(QStringLiteral("param:Destroy.TargetsWithDefinedController-without-producer")));
    EXPECT_EQ(joined(faceReasons("A:SP$ ChooseCard | Choices$ Creature | AtRandom$ True | SubAbility$ DBDestroy\n"
                                 "SVar:DBDestroy:DB$ Destroy | ValidTgts$ Creature | "
                                 "TargetsWithDefinedController$ ChosenCardController\n")),
              QString());
}

TEST(T8ActingPlayerReader, OriginalHostControllerIsAlwaysRead)
{
    // A printed ability's host is its source; a granted one's is the grantor. Either way the resolver knows it.
    EXPECT_EQ(joined(faceReasons("A:SP$ Draw | NumCards$ 1 | Defined$ OriginalHostController\n")), QString());
}

TEST(T8ActingPlayerReader, TokenOwnerTargetedOrControllerNeedsATarget)
{
    EXPECT_EQ(joined(faceReasons("A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBToken\n"
                                 "SVar:DBToken:DB$ Token | TokenScript$ w_1_1 | TokenOwner$ TargetedOrController\n")),
              QString());
    EXPECT_TRUE(faceReasons("A:SP$ Token | TokenScript$ w_1_1 | TokenOwner$ TargetedOrController\n")
                    .contains(QStringLiteral("token-owner:TargetedOrController")));
}

TEST(T8ActingPlayerReader, ControlsAlternativesAreAnOrOfProperties)
{
    // `controlsEnchantment,controlsArtifact`: each part starts from the shared `controls` head.
    const PlayerSpec spec = PlayerSpec::parse(QStringLiteral("Player.controlsEnchantment,controlsArtifact"));
    EXPECT_EQ(spec.kind, PlayerSpec::Kind::ControlsPermanent);
    EXPECT_TRUE(spec.selector.isSupported()) << spec.selector.unsupported.join(',').toStdString();
}

TEST(T8ActingPlayerReader, NewControllerUnreadFormsStayManual)
{
    // NewController$ goes through the same player table, but its accepting table (ControlSpec) is another slice's
    // file, so these forms stay manual here with their own reason for a later slice.
    for (const char *who : {"RememberedController", "Opponent", "NonsenseController"}) {
        EXPECT_TRUE(
            faceReasons(
                QStringLiteral("A:SP$ GainControl | Defined$ Self | NewController$ %1\n").arg(QString::fromLatin1(who)))
                .contains(QStringLiteral("newController:%1").arg(QString::fromLatin1(who))))
            << who;
    }
    // T8-494: the controller of an imprinted card is one player the control reader names.
    EXPECT_FALSE(faceReasons(QStringLiteral("A:SP$ GainControl | Defined$ Self | NewController$ ImprintedController\n"))
                     .contains(QStringLiteral("newController:")));
}
