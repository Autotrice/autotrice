// t8-145: trigger-valid forms not read.
// Drawn ValidCard$ reads the owner forms (`Card.OwnedBy Opponent.!Active` on Tataru Taru): a drawn card is owned
// by its drawer, so the form is the drawer's identity plus whether that player is the active player. Scripts are
// made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
TriggerSpec specOf(const QString &validCard)
{
    return TriggerSpec::parse(ScriptAbility::parse(QStringLiteral("Mode$ Drawn | ValidCard$ ") + validCard +
                                                   QStringLiteral(" | TriggerZones$ Battlefield | Execute$ X")));
}

bool matches(const TriggerSpec &spec, bool isController, bool isTurnPlayer)
{
    TriggerContext context;
    context.subjectIsController = isController;
    context.subjectIsTurnPlayer = isTurnPlayer;
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(TriggerSpec::Event::Drawn);
    return rule && rule->matches(spec, context);
}
} // namespace

TEST(T8_145TriggerValidForms, DrawnOwnedByOpponentNotActiveParses)
{
    const TriggerSpec spec = specOf(QStringLiteral("Card.OwnedBy Opponent.!Active"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(',').toStdString();
    EXPECT_EQ(spec.activator, TriggerSpec::PlayerFilter::Opponent);
    EXPECT_TRUE(spec.activatorNotActive);
}

TEST(T8_145TriggerValidForms, DrawnOwnedByOpponentNotActiveMatchesOnlyOpponentDrawsOutsideTheirTurn)
{
    const TriggerSpec spec = specOf(QStringLiteral("Card.OwnedBy Opponent.!Active"));
    EXPECT_TRUE(matches(spec, false, false)) << "an opponent drew outside their own turn";
    EXPECT_FALSE(matches(spec, false, true)) << "an opponent drew on their own turn";
    EXPECT_FALSE(matches(spec, true, false)) << "the watcher's controller drew";
}

TEST(T8_145TriggerValidForms, DrawnOwnedByFormsReadTheOwnerAsTheActivator)
{
    for (const char *form : {"Card.OwnedBy Opponent", "Card.OwnedBy Player.Opponent", "Card.OppCtrl", "Card.OppOwn"}) {
        const TriggerSpec spec = specOf(QString::fromLatin1(form));
        EXPECT_TRUE(spec.unsupported.isEmpty()) << form;
        EXPECT_EQ(spec.activator, TriggerSpec::PlayerFilter::Opponent) << form;
        EXPECT_FALSE(spec.activatorNotActive) << form;
    }
    const TriggerSpec you = specOf(QStringLiteral("Card.OwnedBy You"));
    EXPECT_TRUE(you.unsupported.isEmpty()) << you.unsupported.join(',').toStdString();
    EXPECT_EQ(you.activator, TriggerSpec::PlayerFilter::You);
}

TEST(T8_145TriggerValidForms, DrawnUnreadableOwnerStaysManual)
{
    const TriggerSpec spec = specOf(QStringLiteral("Card.OwnedBy ParentTarget"));
    EXPECT_TRUE(spec.unsupported.contains(QStringLiteral("trigger-valid:ValidCard.Card.OwnedBy ParentTarget")));
}
