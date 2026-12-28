// t8-307 (part 3): zone words on effects. A spell that moves itself from the stack into the library with
// `Defined$ Self` (Serene Remembrance). Summary Dismissal (stack-wide exile) stays manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

QStringList faceReasons(const QString &script)
{
    const FaceSupport support = checkSupport(CardScript::parse(script).faces[0]);
    QStringList reasons = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    return reasons;
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}

const char *kSerene =
    "Name:Serene Remembrance\nManaCost:G\nTypes:Sorcery\n"
    "A:SP$ ChangeZone | Origin$ Stack | Destination$ Library | Shuffle$ False | RememberChanged$ True | Defined$ Self "
    "| SubAbility$ DBShuffleGrave | SpellDescription$ x\n"
    "SVar:DBShuffleGrave:DB$ ChangeZone | TargetMin$ 0 | TargetMax$ 3 | TargetsWithSameController$ True | ValidTgts$ "
    "Card.Other | Origin$ Graveyard | Destination$ Library | Shuffle$ False | RememberChanged$ True | SubAbility$ "
    "DBShuffleChanged\n"
    "SVar:DBShuffleChanged:DB$ Shuffle | Defined$ RememberedOwner | SubAbility$ DBCleanup | StackDescription$ None\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kSummary =
    "Name:Summary Dismissal\nManaCost:2 U U\nTypes:Instant\n"
    "A:SP$ ChangeZoneAll | ChangeType$ Card.Other | Origin$ Stack | Destination$ Exile | SubAbility$ DBCounter | "
    "SpellDescription$ x\n"
    "SVar:DBCounter:DB$ Counter | Defined$ ValidStack Activated,Triggered\n";

} // namespace

TEST(T8_307ZoneWordsP3, SereneRemembranceIsRead)
{
    const QStringList reasons = faceReasons(QString::fromLatin1(kSerene));
    EXPECT_TRUE(reasons.isEmpty()) << joined(reasons);
}

TEST(T8_307ZoneWordsP3, SummaryDismissalStaysManual)
{
    // Exiling every other spell and countering abilities needs a stack-wide handler the server does not have.
    EXPECT_FALSE(faceReasons(QString::fromLatin1(kSummary)).isEmpty());
}

TEST(T8_307ZoneWordsP3, SelfMoveWithOtherShuffleValueStaysManual)
{
    QString script = QString::fromLatin1(kSerene);
    script.replace(QStringLiteral("Shuffle$ False | RememberChanged$ True | Defined$ Self"),
                   QStringLiteral("Shuffle$ Maybe | RememberChanged$ True | Defined$ Self"));
    EXPECT_FALSE(faceReasons(script).isEmpty());
}
