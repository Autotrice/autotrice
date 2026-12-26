// T8-724b: ControlPlayer `Defined$` / `Controller$` player forms (Cruel Entertainment's two links). Made-up scripts in
// Forge's syntax; no card names are branched on. The deliberate no-client hold stays.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList faceReasons(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:6 B\nTypes:Sorcery\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.removeDuplicates();
    return reasons;
}

const QStringList kHold{QStringLiteral("controlPlayer:no-client")};

} // namespace

TEST(T8ControlPlayerDefined, ChosenControllerOnTargetedPlayerIsRead)
{
    EXPECT_EQ(faceReasons(QStringLiteral("A:SP$ ControlPlayer | ValidTgts$ Player | Controller$ You\n")), kHold);
    // The ControlPlayer link adds nothing of its own to a ChoosePlayer ahead of it (Cruel Entertainment's
    // `Choices$ ThisTargetedPlayer` is that link's reason, left manual).
    const QStringList chain = faceReasons(
        QStringLiteral("A:SP$ ChoosePlayer | ValidTgts$ Player | Choices$ ThisTargetedPlayer | Defined$ You | "
                       "SubAbility$ DB\nSVar:DB:DB$ ControlPlayer | ValidTgts$ Player | Controller$ Player.Chosen\n"));
    EXPECT_FALSE(chain.contains(QStringLiteral("newController:Player.Chosen")));
    EXPECT_FALSE(chain.contains(QStringLiteral("shape:controlPlayerSubject")));
}

TEST(T8ControlPlayerDefined, DefinedPlayerWithParentTargetControllerIsRead)
{
    EXPECT_EQ(faceReasons(QStringLiteral("A:SP$ ControlPlayer | ValidTgts$ Player | SubAbility$ DB\n"
                                         "SVar:DB:DB$ ControlPlayer | Defined$ Targeted | Controller$ ParentTarget\n")),
              kHold);
    EXPECT_EQ(faceReasons(QStringLiteral("A:SP$ ControlPlayer | Defined$ You | Controller$ Player.Chosen\n"))
                  .contains(QStringLiteral("defined:You")),
              false);
}

TEST(T8ControlPlayerDefined, UnreadWordsKeepTheirReason)
{
    const QStringList defined = faceReasons(QStringLiteral("A:SP$ ControlPlayer | Defined$ Bogus\n"));
    EXPECT_TRUE(defined.contains(QStringLiteral("defined:Bogus")));
    const QStringList controller =
        faceReasons(QStringLiteral("A:SP$ ControlPlayer | ValidTgts$ Player | Controller$ Bogus\n"));
    EXPECT_TRUE(controller.contains(QStringLiteral("newController:Bogus")));
}

TEST(T8ControlPlayerDefined, OnlyTheListedWordsAreRead)
{
    // Player words the shared resolver knows but this handler does not list stay manual.
    for (const char *word : {"TriggeredPlayer", "TargetedPlayer", "ChosenPlayer", "EnchantedPlayer"}) {
        EXPECT_TRUE(faceReasons(QStringLiteral("A:SP$ ControlPlayer | Defined$ %1\n").arg(QLatin1String(word)))
                        .contains(QStringLiteral("controlPlayer:defined:%1").arg(QLatin1String(word))))
            << word;
        EXPECT_TRUE(
            faceReasons(
                QStringLiteral("A:SP$ ControlPlayer | ValidTgts$ Player | Controller$ %1\n").arg(QLatin1String(word)))
                .contains(QStringLiteral("controlPlayer:controller:%1").arg(QLatin1String(word))))
            << word;
    }
}

TEST(T8ControlPlayerDefined, ChainWordsNeedTheChainToSupplyThem)
{
    // No earlier targeting link / ChoosePlayer: the words have nothing to read.
    EXPECT_TRUE(faceReasons(QStringLiteral("A:SP$ ControlPlayer | Defined$ Targeted\n"))
                    .contains(QStringLiteral("defined:ControlPlayer.Targeted")));
    EXPECT_TRUE(faceReasons(QStringLiteral("A:SP$ ControlPlayer | ValidTgts$ Player | Controller$ ParentTarget\n"))
                    .contains(QStringLiteral("defined:ControlPlayer.ParentTarget")));
    EXPECT_TRUE(faceReasons(QStringLiteral("A:SP$ ControlPlayer | ValidTgts$ Player | Controller$ Player.Chosen\n"))
                    .contains(QStringLiteral("defined:ControlPlayer.Player.Chosen")));
    // A targeting link that is itself the parent's: ParentTarget beside an own ValidTgts$ is its own target.
    EXPECT_TRUE(
        faceReasons(QStringLiteral("A:SP$ ControlPlayer | ValidTgts$ Player | SubAbility$ DB\n"
                                   "SVar:DB:DB$ ControlPlayer | ValidTgts$ Player | Controller$ ParentTarget\n"))
            .contains(QStringLiteral("defined:ControlPlayer.ParentTarget")));
}
